#include "JackAudioEngine.h"

#include <algorithm>
#include <atomic>

#include <juce_audio_utils/juce_audio_utils.h>

namespace {
const char* const jackClientName = "EffectBox";
} // namespace

//==============================================================================
JackAudioEngine::JackAudioEngine(PluginGraph& g, juce::AudioProcessorPlayer& p)
    : juce::AudioIODevice(jackClientName, "JACK"),
      graph(g),
      player(p)
{
}

JackAudioEngine::~JackAudioEngine() noexcept
{
	stop();
}

//==============================================================================
bool JackAudioEngine::start()
{
	jack_status_t status = {};

	// JackUseExactName: without it jack_client_open would silently create
	// "EffectBox-2" when a stale client holds the name, and external
	// connections to "EffectBox:..." would go nowhere
	client = jack_client_open(
	    jackClientName, static_cast<jack_options_t>(JackNoStartServer | JackUseExactName), &status);

	if (client == nullptr)
	{
		// the engine is a JACK client: without a running server it cannot
		// produce audio at all; a stale client with the same name also
		// fails here
		std::cerr << "JACK: cannot connect to the JACK server" << std::endl;
		return false;
	}

	std::cerr << "JACK: client '" << jack_get_client_name(client) << "', sampleRate="
	          << jack_get_sample_rate(client) << ", bufferSize=" << jack_get_buffer_size(client)
	          << std::endl;

	jack_set_process_callback(client, &JackAudioEngine::processCallbackThunk, this);
	jack_on_shutdown(client, &JackAudioEngine::shutdownCallback, this);

	updatePorts();
	updateGraphLayout();

	// tells the player about the device (sample rate, block size, channel
	// count) and prepares the graph
	player.audioDeviceAboutToStart(this);

	if (jack_activate(client) != 0)
	{
		std::cerr << "JACK: failed to activate the client" << std::endl;
		player.audioDeviceStopped();
		jack_client_close(client);
		client = nullptr;
		return false;
	}

	return true;
}

void JackAudioEngine::stop()
{
	if (client == nullptr)
		return;

	// stops the process callback before touching the ports
	jack_deactivate(client);
	player.audioDeviceStopped();

	{
		const std::lock_guard lock(portMutex);

		for (auto& p : inputPorts)
			if (p.port != nullptr)
				jack_port_unregister(client, p.port);

		for (auto& p : outputPorts)
			if (p.port != nullptr)
				jack_port_unregister(client, p.port);

		inputPorts.clear();
		outputPorts.clear();
	}

	jack_on_shutdown(client, nullptr, nullptr);
	jack_client_close(client);
	client = nullptr;
}

//==============================================================================
int JackAudioEngine::portCount(bool isInput) const
{
	const std::lock_guard lock(portMutex);
	return static_cast<int>((isInput ? inputPorts : outputPorts).size());
}

std::string JackAudioEngine::portNameFor(const GraphIOEndpoint& endpoint, int index, bool isInput) const
{
	// ':' is the client/port separator in JACK names
	auto name = endpoint.name.toStdString();
	std::replace(name.begin(), name.end(), ':', '_');

	if (name.empty())
		name = std::string(isInput ? "input_" : "output_") + std::to_string(index + 1);

	return name;
}

void JackAudioEngine::updatePorts()
{
	if (client == nullptr)
		return;

	{
		const std::lock_guard lock(portMutex);
		updatePortSet(inputPorts, true);
		updatePortSet(outputPorts, false);
	}

	updateGraphLayout();

	// the device channel count changed: update the player and re-prepare
	// the graph
	player.audioDeviceAboutToStart(this);

	std::cerr << "JACK: ports in/out=" << portCount(true) << "/" << portCount(false) << std::endl;
}

void JackAudioEngine::updateGraphLayout()
{
	// since JUCE 9 the AudioProcessorPlayer only checks the graph's bus
	// layout (checkBusesLayoutSupported became const) and no longer applies
	// the device's channel count to it. The graph would otherwise stay on
	// its default disabled (zero-channel) layout: the global I/O nodes
	// would have no channels, connections to/from them would be rejected as
	// illegal, and no audio would pass through the graph.
	// channelsFor(n) is a set of n channels; the specific channel types are
	// irrelevant to the player, only the count matters
	const auto channelsFor = [](int n)
	{
		juce::AudioChannelSet set;

		for (int i = 1; i <= n; ++i)
			set.addChannel(static_cast<juce::AudioChannelSet::ChannelType>(i));

		return set;
	};

	const auto ins = channelsFor(portCount(true));
	const auto outs = channelsFor(portCount(false));

	graph.graph.setBusesLayout({{ins}, {outs}});

	// The global I/O nodes keep their own bus layouts (fixed stereo by
	// default); match them to the port count, so that connections from/to
	// channels beyond the second endpoint are legal
	for (auto* node : graph.graph.getNodes())
		if (auto* io =
		        dynamic_cast<juce::AudioProcessorGraph::AudioGraphIOProcessor*>(node->getProcessor()))
		{
			if (io->getType() == juce::AudioProcessorGraph::AudioGraphIOProcessor::audioInputNode)
				io->setChannelLayoutOfBus(false, 0, ins);
			else if (io->getType() == juce::AudioProcessorGraph::AudioGraphIOProcessor::audioOutputNode)
				io->setChannelLayoutOfBus(true, 0, outs);
		}

	// setBusesLayout()/setChannelLayoutOfBus() do not rebuild the graph:
	// the RenderSequence built at prepareToPlay() would keep the old
	// IO-node layouts (0 channels), so connections to/from them would
	// render no audio even though they are legal. Rebuild now that the
	// layouts match the port count; rebuild() is sync on the message
	// thread and re-applies setParentGraph() to the IO nodes.
	graph.graph.rebuild();
}

void JackAudioEngine::updatePortSet(std::vector<Port>& ports, bool isInput)
{
	const auto& endpoints = isInput ? graph.inputs : graph.outputs;
	std::vector<Port> desired;
	desired.reserve(endpoints.size());

	for (int i = 0; i < (int)endpoints.size(); ++i)
		desired.push_back({portNameFor(endpoints[(size_t)i], i, isInput)});

	std::vector<Port> next;
	next.reserve(desired.size());

	for (auto& d : desired)
	{
		// keep the existing port if the endpoint kept its name, so that the
		// user's external connections survive an unrelated endpoint edit
		for (auto& p : ports)
			if (p.port != nullptr && p.name == d.name)
				d.port = p.port;

		if (d.port == nullptr)
			d.port =
			    jack_port_register(client, d.name.c_str(), JACK_DEFAULT_AUDIO_TYPE,
			                      isInput ? JackPortIsInput : JackPortIsOutput, 0);

		next.push_back(std::move(d));
	}

	// drop the ports that no longer have an endpoint behind them
	for (auto& p : ports)
	{
		if (p.port == nullptr)
			continue;

		const auto kept = std::any_of(next.begin(), next.end(),
		                              [&p](const Port& k) { return k.port == p.port; });

		if (!kept)
			jack_port_unregister(client, p.port);
	}

	ports = std::move(next);
}

//==============================================================================
int JackAudioEngine::processCallbackThunk(jack_nframes_t nframes, void* arg)
{
	if (arg != nullptr)
		static_cast<JackAudioEngine*>(arg)->processCallback(nframes);

	return 0;
}

void JackAudioEngine::processCallback(jack_nframes_t nframes)
{
	std::vector<const float*> in;
	std::vector<float*> out;

	{
		const std::lock_guard lock(portMutex);

		in.reserve(inputPorts.size());

		for (const auto& p : inputPorts)
			if (p.port != nullptr)
				in.push_back(static_cast<const float*>(jack_port_get_buffer(p.port, nframes)));

		out.reserve(outputPorts.size());

		for (const auto& p : outputPorts)
			if (p.port != nullptr)
				out.push_back(static_cast<float*>(jack_port_get_buffer(p.port, nframes)));
	}

	// No graph IO endpoints at all (an empty graph): nothing to process.
	if (in.empty() && out.empty())
		return;

	// DIAG (temporary): is there data in the JACK buffers and in the graph
	// output? Remove once the no-audio issue is resolved.
	static std::atomic<int> blockCounter{0};

	if ((++blockCounter % 500) == 0)
	{
		const auto describe = [](const float* p, int n)
		{
			const auto range = juce::FloatVectorOperations::findMinAndMax(p, n);
			return juce::String(range.getStart(), 3) + ".." + juce::String(range.getEnd(), 3);
		};

		std::cerr << "JACK[diag] in0=" << (in.empty() ? std::string{"n/a"}
		                                             : describe(in.front(), static_cast<int>(nframes)))
		          << " out0=" << (out.empty() ? std::string{"n/a"}
		                                      : describe(out.front(), static_cast<int>(nframes)))
		          << std::endl;
	}

	// In the future the MIDI graph endpoints (PluginGraph MIDI in/out nodes)
	// will be served by JACK "midi/raw" ports feeding
	// player.getMidiMessageCollector(); for now the engine exposes audio only.

	player.audioDeviceIOCallbackWithContext(in.data(), static_cast<int>(in.size()),
	                                        out.data(), static_cast<int>(out.size()),
	                                        static_cast<int>(nframes), {});
}

void JackAudioEngine::shutdownCallback(void* arg)
{
	auto* self = static_cast<JackAudioEngine*>(arg);
	self->client = nullptr;

	// the JACK server went away: the engine has no audio path, exit
	juce::JUCEApplicationBase::quit();
}

//==============================================================================
// The port sets are updated on the message thread; these queries are only
// used to prepare the player and by diagnostics, so a simple snapshot is fine.
juce::StringArray JackAudioEngine::getInputChannelNames()
{
	const std::lock_guard lock(portMutex);
	juce::StringArray names;
	for (const auto& p : inputPorts)
		names.add(p.name);
	return names;
}

juce::StringArray JackAudioEngine::getOutputChannelNames()
{
	const std::lock_guard lock(portMutex);
	juce::StringArray names;
	for (const auto& p : outputPorts)
		names.add(p.name);
	return names;
}

juce::Array<double> JackAudioEngine::getAvailableSampleRates()
{
	juce::Array<double> rates;
	if (client != nullptr)
		rates.add(static_cast<double>(jack_get_sample_rate(client)));
	return rates;
}

juce::Array<int> JackAudioEngine::getAvailableBufferSizes()
{
	juce::Array<int> sizes;
	if (client != nullptr)
		sizes.add(static_cast<int>(jack_get_buffer_size(client)));
	return sizes;
}

int JackAudioEngine::getDefaultBufferSize()
{
	return getCurrentBufferSizeSamples();
}

int JackAudioEngine::getCurrentBufferSizeSamples()
{
	return client != nullptr ? static_cast<int>(jack_get_buffer_size(client)) : 0;
}

double JackAudioEngine::getCurrentSampleRate()
{
	return client != nullptr ? static_cast<double>(jack_get_sample_rate(client)) : 0.0;
}

juce::BigInteger JackAudioEngine::getActiveInputChannels() const
{
	return juce::BigInteger().setRange(0, portCount(true), true);
}

juce::BigInteger JackAudioEngine::getActiveOutputChannels() const
{
	return juce::BigInteger().setRange(0, portCount(false), true);
}
