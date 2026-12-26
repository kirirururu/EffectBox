#include "CustomPluginScanner.h"
#include "EngineServer.h"
#include "InternalPlugins.h"
#include "JackAudioEngine.h"

#include <memory>

extern const char* processUID;

//==============================================================================
enum class AutoScale
{
	scaled,
	unscaled,
	useDefault
};

constexpr bool autoScaleOptionAvailable =
#if JUCE_WINDOWS && JUCE_WIN_PER_MONITOR_DPI_AWARE
    true;
#else
    false;
#endif

ApplicationCommandManager& getCommandManager();
ApplicationProperties& getAppProperties();
AutoScale getAutoScaleValueForPlugin(const String&);
void setAutoScaleValueForPlugin(const String&, AutoScale);
bool shouldAutoScalePlugin(const PluginDescription&);
void addPluginAutoScaleOptionsSubMenu(const AudioPluginInstance*, PopupMenu&);

//==============================================================================
class PluginScannerSubprocess final : private ChildProcessWorker, private AsyncUpdater
{
public:
	PluginScannerSubprocess() { addDefaultFormatsToManager(formatManager); }

	using ChildProcessWorker::initialiseFromCommandLine;

	void handleMessageFromCoordinator(const MemoryBlock& mb) override
	{
		if (mb.isEmpty())
			return;

		const std::lock_guard<std::mutex> lock(mutex);

		if (const auto results = doScan(mb); !results.isEmpty())
		{
			sendResults(results);
		}
		else
		{
			pendingBlocks.emplace(mb);
			triggerAsyncUpdate();
		}
	}

	void handleConnectionLost() override { JUCEApplicationBase::quit(); }

	void handleAsyncUpdate() override
	{
		for (;;)
		{
			const std::lock_guard<std::mutex> lock(mutex);

			if (pendingBlocks.empty())
				return;

			sendResults(doScan(pendingBlocks.front()));
			pendingBlocks.pop();
		}
	}

private:
	OwnedArray<PluginDescription> doScan(const MemoryBlock& block) const
	{
		MemoryInputStream stream{block, false};
		const auto formatName = stream.readString();
		const auto identifier = stream.readString();

		PluginDescription pd;
		pd.fileOrIdentifier = identifier;
		pd.uniqueId = pd.deprecatedUid = 0;

		const auto matchingFormat = [&]() -> AudioPluginFormat*
		{
			for (auto* format : formatManager.getFormats())
				if (format->getName() == formatName)
					return format;

			return nullptr;
		}();

		OwnedArray<PluginDescription> results;

		if (matchingFormat != nullptr &&
		    (MessageManager::getInstance()->isThisTheMessageThread() ||
		     matchingFormat->requiresUnblockedMessageThreadDuringCreation(pd)))
		{
			matchingFormat->findAllTypesForFile(results, identifier);
		}

		return results;
	}

	void sendResults(const OwnedArray<PluginDescription>& results)
	{
		XmlElement xml("LIST");

		for (const auto& desc : results)
			xml.addChildElement(desc->createXml().release());

		const auto str = xml.toString();
		sendMessageToCoordinator({str.toRawUTF8(), str.getNumBytesAsUTF8()});
	}

	std::mutex mutex;
	std::queue<MemoryBlock> pendingBlocks;
	AudioPluginFormatManager formatManager;
};

//==============================================================================
class EngineApp final : public JUCEApplication
{
public:
	void initialise(const String& commandLine) override
	{
		auto scannerSubprocess = std::make_unique<PluginScannerSubprocess>();

		if (scannerSubprocess->initialiseFromCommandLine(commandLine, processUID))
		{
			storedScannerSubprocess = std::move(scannerSubprocess);
			return;
		}

		PropertiesFile::Options options;
		options.applicationName = "EffectBox";
		options.filenameSuffix = "engine_settings";

		appProperties = std::make_unique<ApplicationProperties>();
		appProperties->setStorageParameters(options);

		addDefaultFormatsToManager(formatManager);
		formatManager.addFormat(std::make_unique<InternalPluginFormat>());

		for (auto* format : formatManager.getFormats())
			if (auto* settings = getAppProperties().getUserSettings())
				format->searchPathsForPlugins(
				    PluginListComponent::getLastSearchPath(*settings, *format), false, false);

		knownPluginList.setCustomScanner(std::make_unique<CustomPluginScanner>());

		graph.reset(new PluginGraph(formatManager, knownPluginList));

		// without these the engine would start with no IO endpoints and no
		// global I/O nodes: zero JACK ports, a zero-channel graph layout and
		// connections from the global input rejected until the first New/Load
		graph->ensureGlobalIONodes();
		graph->seedDefaultIO();

		// Seeding calls changed(), but the initial graph is not an unsaved
		// edit: a fresh start must not prompt to save on close.
		graph->setChangedFlag(false);

		graphPlayer = std::make_unique<AudioProcessorPlayer>(getAppProperties().getUserSettings()
			    ->getBoolValue("doublePrecisionProcessing", false));
		graphPlayer->setProcessor(&graph->graph);

		jackAudio = std::make_unique<JackAudioEngine>(*graph, *graphPlayer);

		if (!jackAudio->start())
		{
			// no JACK server: the engine has no audio path, so it doesn't start
			JUCEApplicationBase::quit();
			return;
		}

		server = std::make_unique<EngineServer>(*graph, *graphPlayer, knownPluginList, formatManager,
		                                       *jackAudio);

		// Notification callbacks are already registered (before jack_activate);
		// this only assigns the hook the server sends events from.
		jackAudio->onGraphChanged = [this] { server->sendJackGraphChanged(); };

		graph->onPluginCreateFailed = [this](const PluginDescription& description, const String& error)
		{ server->sendPluginCreateFailed(description, error); };

		graph->onIOChanged = [this]
		{
			if (jackAudio != nullptr)
				jackAudio->updatePorts();
		};

		if (auto savedPluginList = getAppProperties().getUserSettings()->getXmlValue("pluginList"))
			knownPluginList.recreateFromXml(*savedPluginList);

		InternalPluginFormat internalFormat;
		for (const auto& t : internalFormat.getAllTypes())
			knownPluginList.addType(t);
	}

	void shutdown() override
	{
		if (jackAudio != nullptr)
			jackAudio->stop();

		jackAudio = nullptr;
		graph = nullptr;

		appProperties = nullptr;
	}

	bool moreThanOneInstanceAllowed() override { return true; }

	const String getApplicationName() override { return "EffectBox Engine"; }
	const String getApplicationVersion() override { return "0.1.0"; }

	ApplicationCommandManager commandManager;
	std::unique_ptr<ApplicationProperties> appProperties;

private:
	AudioPluginFormatManager formatManager;
	KnownPluginList knownPluginList;
	std::unique_ptr<AudioProcessorPlayer> graphPlayer;

	std::unique_ptr<PluginGraph> graph;
	std::unique_ptr<EngineServer> server;
	std::unique_ptr<JackAudioEngine> jackAudio;
	std::unique_ptr<PluginScannerSubprocess> storedScannerSubprocess;
};

//==============================================================================
ApplicationCommandManager& getCommandManager()
{
	return static_cast<EngineApp&>(*JUCEApplication::getInstance()).commandManager;
}

ApplicationProperties& getAppProperties()
{
	return *static_cast<EngineApp&>(*JUCEApplication::getInstance()).appProperties;
}

//==============================================================================
static AutoScale autoScaleFromString(StringRef str)
{
	if (str.isEmpty())
		return AutoScale::useDefault;
	if (str == CharPointer_ASCII{"0"})
		return AutoScale::scaled;
	if (str == CharPointer_ASCII{"1"})
		return AutoScale::unscaled;

	jassertfalse;
	return AutoScale::useDefault;
}

static const char* autoScaleToString(AutoScale autoScale)
{
	if (autoScale == AutoScale::scaled)
		return "0";
	if (autoScale == AutoScale::unscaled)
		return "1";

	return {};
}

AutoScale getAutoScaleValueForPlugin(const String& identifier)
{
	if (identifier.isNotEmpty())
	{
		auto plugins = StringArray::fromLines(
		    getAppProperties().getUserSettings()->getValue("autoScalePlugins"));
		plugins.removeEmptyStrings();

		for (auto& plugin : plugins)
		{
			auto fromIdentifier = plugin.fromFirstOccurrenceOf(identifier, false, false);

			if (fromIdentifier.isNotEmpty())
				return autoScaleFromString(
				    fromIdentifier.fromFirstOccurrenceOf(":", false, false));
		}
	}

	return AutoScale::useDefault;
}

void setAutoScaleValueForPlugin(const String& identifier, AutoScale s)
{
	auto plugins =
	    StringArray::fromLines(getAppProperties().getUserSettings()->getValue("autoScalePlugins"));
	plugins.removeEmptyStrings();

	const auto index = [identifier, plugins]
	{
		const auto it = std::ranges::find_if(plugins, [&](const String& str)
		                                     { return str.startsWith(identifier); });

		return static_cast<int>(std::distance(plugins.begin(), it));
	}();

	if (s == AutoScale::useDefault && index != plugins.size())
	{
		plugins.remove(index);
	}
	else
	{
		auto str = identifier + ":" + autoScaleToString(s);

		if (index != plugins.size())
			plugins.getReference(index) = str;
		else
			plugins.add(str);
	}

	getAppProperties().getUserSettings()->setValue("autoScalePlugins",
	                                               plugins.joinIntoString("\n"));
}

static bool isAutoScaleAvailableForPlugin(const PluginDescription& description)
{
	return autoScaleOptionAvailable
	       && (description.pluginFormatName.containsIgnoreCase("VST")
	           || description.pluginFormatName.containsIgnoreCase("LV2"));
}

bool shouldAutoScalePlugin(const PluginDescription& description)
{
	if (!isAutoScaleAvailableForPlugin(description))
		return false;

	const auto scaleValue = getAutoScaleValueForPlugin(description.fileOrIdentifier);

	return (scaleValue == AutoScale::scaled
	        || (scaleValue == AutoScale::useDefault
	            && getAppProperties().getUserSettings()->getBoolValue("autoScalePluginWindows")));
}

void addPluginAutoScaleOptionsSubMenu(const AudioPluginInstance* pluginInstance,
                                      PopupMenu& menu)
{
	if (pluginInstance == nullptr)
		return;

	auto description = pluginInstance->getPluginDescription();

	if (!isAutoScaleAvailableForPlugin(description))
		return;

	auto identifier = description.fileOrIdentifier;

	PopupMenu autoScaleMenu;

	autoScaleMenu.addItem(
	    "Default", true, getAutoScaleValueForPlugin(identifier) == AutoScale::useDefault,
	    [identifier] { setAutoScaleValueForPlugin(identifier, AutoScale::useDefault); });

	autoScaleMenu.addItem("Enabled", true,
	                      getAutoScaleValueForPlugin(identifier) == AutoScale::scaled,
	                      [identifier] { setAutoScaleValueForPlugin(identifier, AutoScale::scaled); });

	autoScaleMenu.addItem("Disabled", true,
	                      getAutoScaleValueForPlugin(identifier) == AutoScale::unscaled,
	                      [identifier]
	                      { setAutoScaleValueForPlugin(identifier, AutoScale::unscaled); });

	menu.addSubMenu("Auto-scale window", autoScaleMenu);
}

START_JUCE_APPLICATION(EngineApp)
