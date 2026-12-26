#pragma once

#include "Common.h"
#include "EffectBoxTypes.pb.h"
#include "PluginGraph.h"

#include <jack/jack.h>
#include <juce_audio_devices/juce_audio_devices.h>

#include <atomic>
#include <functional>
#include <mutex>
#include <string>
#include <vector>

namespace juce {
class AudioProcessorPlayer;
} // namespace juce

/**
    Presents the engine as a single JACK client.

    The client exposes one mono port per graph IO endpoint (the endpoints of
    PluginGraph::inputs/outputs), so that the ports can be routed externally
    (e.g. in qjackctl) to the audio hardware or to other JACK clients.

    The class also acts as the AudioIODevice that feeds the graph player.
*/
class JackAudioEngine final : public juce::AudioIODevice
{
public:
	JackAudioEngine(PluginGraph& graph, juce::AudioProcessorPlayer& player);
	~JackAudioEngine() noexcept override;

	/** Opens the JACK client and registers the ports for the current graph
	    IO endpoints.

	    Returns false if no JACK server is running; in that case the engine has
	    nowhere to send audio and should not start.
	*/
	bool start();

	/** Deactivates and closes the client. */
	void stop() override;

	/** Re-syncs the registered ports with the current graph IO endpoints
	    (message thread). */
	void updatePorts();

	/** Builds a snapshot of the whole JACK server graph: every client and
	    its audio/MIDI ports, plus every connection between output ports
	    and their destinations.

	    Must be called on the message thread: jack_port_get_all_connections()
	    is forbidden from JACK event callbacks. */
	proto::JackGraphSnapshot snapshot();

	/** Connects (or disconnects) two ports by full name ("client:port").
	    Message thread. Returns false if the server rejected the operation. */
	bool connectPorts(const std::string& source, const std::string& destination);
	bool disconnectPorts(const std::string& source, const std::string& destination);

	/** Invoked (JACK notification thread) whenever a client or port is
	    registered/unregistered, a port is connected/disconnected or renamed,
	    or the graph is reordered. The handler must queue the work to the
	    message thread itself; it is set by the app once the RPC server
	    exists (notification callbacks are registered before jack_activate,
	    the hook may be assigned later). */
	std::function<void()> onGraphChanged;

	//==============================================================================
	// juce::AudioIODevice
	juce::StringArray getOutputChannelNames() override;
	juce::StringArray getInputChannelNames() override;
	juce::Array<double> getAvailableSampleRates() override;
	juce::Array<int> getAvailableBufferSizes() override;
	int getDefaultBufferSize() override;
	juce::String open(const juce::BigInteger&, const juce::BigInteger&, double, int) override
	{
		return {};
	}
	void close() override { stop(); }
	bool isOpen() override { return client != nullptr; }
	void start(juce::AudioIODeviceCallback*) override { }
	bool isPlaying() override { return client != nullptr; }
	juce::String getLastError() override { return {}; }
	int getCurrentBufferSizeSamples() override;
	double getCurrentSampleRate() override;
	int getCurrentBitDepth() override { return 32; }
	juce::BigInteger getActiveOutputChannels() const override;
	juce::BigInteger getActiveInputChannels() const override;
	int getOutputLatencyInSamples() override { return 0; }
	int getInputLatencyInSamples() override { return 0; }
	int getXRunCount() const noexcept override { return 0; }

private:
	struct Port
	{
		std::string name;
		jack_port_t* port = nullptr;
	};

	static int processCallbackThunk(jack_nframes_t nframes, void* arg);
	void processCallback(jack_nframes_t nframes);
	static void shutdownCallback(void* arg);
	static int bufferSizeCallbackThunk(jack_nframes_t nframes, void* arg);
	void onBufferSizeChanged(jack_nframes_t nframes);

	/** Registers the notification callbacks that report graph changes.
	    Must be called before jack_activate() (JACK forbids it afterwards). */
	void registerNotificationCallbacks();
	static void portRegistrationCallbackThunk(jack_port_id_t port, int registered, void* arg);
	static void clientRegistrationCallbackThunk(const char* name, int registered, void* arg);
	static void portConnectCallbackThunk(jack_port_id_t source, jack_port_id_t destination,
	                                    int connected, void* arg);
	static void portRenameCallbackThunk(jack_port_id_t port, const char* oldName,
	                                    const char* newName, void* arg);
	static int graphOrderCallbackThunk(void* arg);
	void notifyGraphChanged();
	/** Prepares the player from the current device state (message thread). */
	void preparePlayer();

	std::string portNameFor(const GraphIOEndpoint& endpoint, int index, bool isInput) const;
	void updatePortSet(std::vector<Port>& ports, bool isInput);
	int portCount(bool isInput) const;

	/** Sets the graph's bus layout to the current number of client ports. */
	void updateGraphLayout();

	PluginGraph& graph;
	juce::AudioProcessorPlayer& player;

	jack_client_t* client = nullptr;

	// guards the port vectors, which are read from the JACK process thread
	mutable std::mutex portMutex;
	std::vector<Port> inputPorts;
	std::vector<Port> outputPorts;

	// block size the player was last prepared for; 0 until the first
	// preparePlayer() after jack_activate()
	int preparedBufferSize = 0;
	// set by the process thread when it sees a block larger than the
	// prepared one, so that only one re-prepare is queued at a time
	std::atomic<bool> rePreparePending{false};

	JUCE_DECLARE_NON_COPYABLE(JackAudioEngine)
};
