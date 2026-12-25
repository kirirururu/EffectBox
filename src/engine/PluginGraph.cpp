/*
  ==============================================================================

   This file is part of the JUCE framework.
   Copyright (c) Raw Material Software Limited

   JUCE is an open source framework subject to commercial or open source
   licensing.

   By downloading, installing, or using the JUCE framework, or combining the
   JUCE framework with any other source code, object code, content or any other
   copyrightable work, you agree to the terms of the JUCE End User Licence
   Agreement, and all incorporated terms including the JUCE Privacy Policy and
   the JUCE Website Terms of Service, as applicable, which will bind you. If you
   do not agree to the terms of these agreements, we will not license the JUCE
   framework to you, and you must discontinue the installation or download
   process and cease use of the JUCE framework.

   JUCE End User Licence Agreement: https://juce.com/legal/juce-9-licence/
   JUCE Privacy Policy: https://juce.com/juce-privacy-policy
   JUCE Website Terms of Service: https://juce.com/juce-website-terms-of-service/

   Or:

   You may also use this code under the terms of the AGPLv3:
   https://www.gnu.org/licenses/agpl-3.0.en.html

   THE JUCE FRAMEWORK IS PROVIDED "AS IS" WITHOUT ANY WARRANTY, AND ALL
   WARRANTIES, WHETHER EXPRESSED OR IMPLIED, INCLUDING WARRANTY OF
   MERCHANTABILITY OR FITNESS FOR A PARTICULAR PURPOSE, ARE DISCLAIMED.

  ==============================================================================
*/

#include "PluginGraph.h"
#include "InternalPlugins.h"

bool shouldAutoScalePlugin(const PluginDescription&);
ApplicationCommandManager& getCommandManager();
ApplicationProperties& getAppProperties();

static std::unique_ptr<ScopedDPIAwarenessDisabler>
makeDPIAwarenessDisablerForPlugin(const PluginDescription& desc)
{
	return shouldAutoScalePlugin(desc) ? std::make_unique<ScopedDPIAwarenessDisabler>() : nullptr;
}

//==============================================================================
PluginGraph::PluginGraph(AudioPluginFormatManager& fm, KnownPluginList& kpl)
    : FileBasedDocument(GRAPH_FILE_SUFFIX, String{"*"} + GRAPH_FILE_SUFFIX, "Load a graph", "Save a graph"),
      formatManager(fm),
      knownPlugins(kpl)
{
	graph.addListener(this);
}

PluginGraph::~PluginGraph()
{
	graph.removeListener(this);
	graph.removeChangeListener(this);
	graph.clear();
}

PluginGraph::NodeID PluginGraph::getNextUID() noexcept
{
	return PluginGraph::NodeID(++(lastUID.uid));
}

//==============================================================================
void PluginGraph::changeListenerCallback(ChangeBroadcaster*)
{
	changed();

	for (int i = activePluginWindows.size(); --i >= 0;)
		if (!graph.getNodes().contains(activePluginWindows.getUnchecked(i)->node))
			activePluginWindows.remove(i);
}

AudioProcessorGraph::Node::Ptr PluginGraph::getNodeForName(const String& name) const
{
	for (auto* node : graph.getNodes())
		if (auto p = node->getProcessor())
			if (p->getName().equalsIgnoreCase(name))
				return node;

	return nullptr;
}

void PluginGraph::addPlugin(const String& identifierString, Point<double> pos)
{
	if (auto plugin = knownPlugins.getTypeForIdentifierString(identifierString))
		addPlugin(*plugin, pos);
}

void PluginGraph::addPlugin(const PluginDescription& desc, Point<double> pos)
{
	std::shared_ptr<ScopedDPIAwarenessDisabler> dpiDisabler =
	    makeDPIAwarenessDisablerForPlugin(desc);

	formatManager.createPluginInstanceAsync(
	    desc, graph.getSampleRate(), graph.getBlockSize(),
	    [this, desc, pos,
	     dpiDisabler](std::unique_ptr<AudioPluginInstance> instance, const String& error)
	    { addPluginCallback(std::move(instance), error, pos, desc); });
}

void PluginGraph::addPluginCallback(std::unique_ptr<AudioPluginInstance> instance,
                                    const String& error,
                                    Point<double> pos,
                                    const PluginDescription& description)
{
	if (instance == nullptr)
	{
		if (onPluginCreateFailed != nullptr)
			onPluginCreateFailed(description, error);
	}
	else
	{
		instance->enableAllBuses();

		if (auto node = graph.addNode(std::move(instance)))
		{
			node->properties.set("x", pos.x);
			node->properties.set("y", pos.y);
			changed();
		}
	}
}

void PluginGraph::setNodePosition(NodeID nodeID, Point<double> pos)
{
	if (auto* n = graph.getNodeForId(nodeID))
	{
		n->properties.set("x", jlimit(0.0, 1.0, pos.x));
		n->properties.set("y", jlimit(0.0, 1.0, pos.y));
	}
}

Point<double> PluginGraph::getNodePosition(NodeID nodeID) const
{
	if (auto* n = graph.getNodeForId(nodeID))
		return {static_cast<double>(n->properties["x"]), static_cast<double>(n->properties["y"])};

	return {};
}

//==============================================================================
Uuid PluginGraph::addIOEndpoint(const String& name, bool isInput)
{
	GraphIOEndpoint e;
	e.id = Uuid();
	e.name = name;

	ioVector(isInput).push_back(e);
	changed();
	notifyIOChanged();

	return e.id;
}

void PluginGraph::removeIOEndpoint(const Uuid& id, bool isInput)
{
	auto& v = ioVector(isInput);

	int i = (int)(v.size());
	while (--i >= 0)
		if (v[(size_t)i].id == id)
			v.erase(v.begin() + i);

	changed();
	notifyIOChanged();
}

void PluginGraph::setIOEndpointName(const Uuid& id, const String& name, bool isInput)
{
	if (auto* e = findIOEndpoint(id, isInput))
	{
		e->name = name;
		changed();
		notifyIOChanged();
	}
}

GraphIOEndpoint* PluginGraph::findIOEndpoint(const Uuid& id, bool isInput)
{
	for (auto& e : ioVector(isInput))
		if (e.id == id)
			return &e;

	return nullptr;
}

int PluginGraph::indexOfIOEndpoint(const Uuid& id, bool isInput)
{
	const auto& v = ioVector(isInput);

	for (size_t i = 0; i < v.size(); ++i)
		if (v[i].id == id)
			return static_cast<int>(i);

	return -1;
}

bool PluginGraph::hasGlobalIONode(AudioProcessorGraph::AudioGraphIOProcessor::IODeviceType type) const
{
	for (auto* node : graph.getNodes())
		if (const auto* io =
		        dynamic_cast<AudioProcessorGraph::AudioGraphIOProcessor*>(node->getProcessor()))
			if (io->getType() == type)
				return true;

	return false;
}

void PluginGraph::addGlobalIONode(AudioProcessorGraph::AudioGraphIOProcessor::IODeviceType type,
                                  std::optional<NodeID> nodeID)
{
	// addNode() with an explicit id that is already taken returns nullptr;
	// a duplicate global node of the same type would only confuse the
	// snapshot's global_input/output_node fields
	if (hasGlobalIONode(type))
		return;

	auto node = std::make_unique<AudioProcessorGraph::AudioGraphIOProcessor>(type);

	if (nodeID.has_value())
		graph.addNode(std::move(node), *nodeID);
	else
		graph.addNode(std::move(node));
}

void PluginGraph::ensureGlobalIONodes()
{
	// Synchronous, unlike addPlugin() which defers creation to a message:
	// the nodes must exist before JackAudioEngine syncs the layout and
	// before the UI can send a connection referencing them.
	for (const auto type :
	     {AudioProcessorGraph::AudioGraphIOProcessor::audioInputNode,
	      AudioProcessorGraph::AudioGraphIOProcessor::midiInputNode,
	      AudioProcessorGraph::AudioGraphIOProcessor::audioOutputNode,
	      AudioProcessorGraph::AudioGraphIOProcessor::midiOutputNode})
		addGlobalIONode(type);

	changed();
}

void PluginGraph::seedDefaultIO()
{
	inputs.clear();
	outputs.clear();

	for (int i = 1; i <= defaultNumIOEndpoints; ++i)
	{
		GraphIOEndpoint in, out;
		in.id = Uuid();
		in.name = "Input " + String(i);

		out.id = Uuid();
		out.name = "Output " + String(i);

		inputs.push_back(in);
		outputs.push_back(out);
	}

	changed();
	notifyIOChanged();
}

//==============================================================================
void PluginGraph::clear()
{
	closeAnyOpenPluginWindows();
	graph.clear();
	changed();
}

PluginWindow* PluginGraph::getOrCreateWindowFor(AudioProcessorGraph::Node* node,
                                                PluginWindow::Type type)
{
	jassert(node != nullptr);

	for (auto* w : activePluginWindows)
		if (w->node.get() == node && w->type == type)
			return w;

	if (auto* processor = node->getProcessor())
	{
		if (auto* plugin = dynamic_cast<AudioPluginInstance*>(processor))
		{
			auto description = plugin->getPluginDescription();

			if (!plugin->hasEditor() && description.pluginFormatName == "Internal")
				return nullptr;

			auto localDpiDisabler = makeDPIAwarenessDisablerForPlugin(description);
			return activePluginWindows.add(new PluginWindow(node, type, activePluginWindows,
			                                                getCommandManager().getKeyMappings()));
		}
	}

	return nullptr;
}

bool PluginGraph::closeAnyOpenPluginWindows()
{
	bool wasEmpty = activePluginWindows.isEmpty();
	activePluginWindows.clear();
	return !wasEmpty;
}

//==============================================================================
String PluginGraph::getDocumentTitle()
{
	if (!getFile().exists())
		return "Unnamed";

	return getFile().getFileNameWithoutExtension();
}

void PluginGraph::newDocument()
{
	clear();
	setFile({});

	graph.removeChangeListener(this);

	// The global I/O nodes are engine-side, not plugins: create them
	// synchronously so seedDefaultIO()'s notifyIOChanged() already finds
	// them when JackAudioEngine syncs the layout, and a connection made
	// right after "New" refers to an existing node.
	ensureGlobalIONodes();

	seedDefaultIO();

	MessageManager::callAsync(
	    [this]
	    {
		    setChangedFlag(false);
		    graph.addChangeListener(this);
	    });
}

Result PluginGraph::loadDocument(const File& file)
{
	if (auto xml = parseXMLIfTagMatches(file, "FILTERGRAPH"))
	{
		graph.removeChangeListener(this);
		restoreFromXml(*xml);

		MessageManager::callAsync(
		    [this]
		    {
			    setChangedFlag(false);
			    graph.addChangeListener(this);
		    });

		return Result::ok();
	}

	return Result::fail("Not a valid graph file");
}

Result PluginGraph::saveDocument(const File& file)
{
	auto xml = createXml();

	if (!xml->writeTo(file, {}))
		return Result::fail("Couldn't write to the file");

	return Result::ok();
}

File PluginGraph::getLastDocumentOpened()
{
	RecentlyOpenedFilesList recentFiles;
	recentFiles.restoreFromString(
	    getAppProperties().getUserSettings()->getValue("recentFilterGraphFiles"));

	return recentFiles.getFile(0);
}

void PluginGraph::setLastDocumentOpened(const File& file)
{
	RecentlyOpenedFilesList recentFiles;
	recentFiles.restoreFromString(
	    getAppProperties().getUserSettings()->getValue("recentFilterGraphFiles"));

	recentFiles.addFile(file);

	getAppProperties().getUserSettings()->setValue("recentFilterGraphFiles", recentFiles.toString());
}

//==============================================================================
static void readBusLayoutFromXml(AudioProcessor::BusesLayout& busesLayout,
                                 AudioProcessor& plugin,
                                 const XmlElement& xml,
                                 bool isInput)
{
	auto& targetBuses = (isInput ? busesLayout.inputBuses : busesLayout.outputBuses);
	int maxNumBuses = 0;

	if (auto* buses = xml.getChildByName(isInput ? "INPUTS" : "OUTPUTS"))
	{
		for (auto* e : buses->getChildWithTagNameIterator("BUS"))
		{
			const int busIdx = e->getIntAttribute("index");
			maxNumBuses = jmax(maxNumBuses, busIdx + 1);

			// the number of buses on busesLayout may not be in sync with the plugin after adding
			// buses because adding an input bus could also add an output bus
			for (int actualIdx = plugin.getBusCount(isInput) - 1; actualIdx < busIdx; ++actualIdx)
				if (!plugin.addBus(isInput))
					return;

			for (int actualIdx = targetBuses.size() - 1; actualIdx < busIdx; ++actualIdx)
				targetBuses.add(plugin.getChannelLayoutOfBus(isInput, busIdx));

			auto layout = e->getStringAttribute("layout");

			if (layout.isNotEmpty())
				targetBuses.getReference(busIdx) = AudioChannelSet::fromAbbreviatedString(layout);
		}
	}

	// if the plugin has more buses than specified in the xml, then try to remove them!
	while (maxNumBuses < targetBuses.size())
	{
		if (!plugin.removeBus(isInput))
			return;

		targetBuses.removeLast();
	}
}

//==============================================================================
static XmlElement* createBusLayoutXml(const AudioProcessor::BusesLayout& layout, const bool isInput)
{
	auto& buses = isInput ? layout.inputBuses : layout.outputBuses;

	auto* xml = new XmlElement(isInput ? "INPUTS" : "OUTPUTS");

	for (int busIdx = 0; busIdx < buses.size(); ++busIdx)
	{
		auto& set = buses.getReference(busIdx);

		auto* bus = xml->createNewChildElement("BUS");
		bus->setAttribute("index", busIdx);
		bus->setAttribute("layout",
		                  set.isDisabled() ? "disabled" : set.getSpeakerArrangementAsString());
	}

	return xml;
}

static XmlElement* createNodeXml(AudioProcessorGraph::Node* const node) noexcept
{
	if (auto* plugin = dynamic_cast<AudioPluginInstance*>(node->getProcessor()))
	{
		auto e = new XmlElement("FILTER");

		e->setAttribute("uid", (int)node->nodeID.uid);
		e->setAttribute("x", node->properties["x"].toString());
		e->setAttribute("y", node->properties["y"].toString());

		for (int i = 0; i < proto::PluginWindowType_ARRAYSIZE; ++i)
		{
			auto type = (PluginWindow::Type)i;

			if (node->properties.contains(PluginWindow::getOpenProp(type)))
			{
				e->setAttribute(PluginWindow::getLastXProp(type),
				                node->properties[PluginWindow::getLastXProp(type)].toString());
				e->setAttribute(PluginWindow::getLastYProp(type),
				                node->properties[PluginWindow::getLastYProp(type)].toString());
				e->setAttribute(PluginWindow::getOpenProp(type),
				                node->properties[PluginWindow::getOpenProp(type)].toString());
			}
		}

		{
			PluginDescription pd;
			plugin->fillInPluginDescription(pd);
			e->addChildElement(pd.createXml().release());
		}

		{
			MemoryBlock m;
			node->getProcessor()->getStateInformation(m);
			e->createNewChildElement("STATE")->addTextElement(m.toBase64Encoding());
		}

		auto layout = plugin->getBusesLayout();

		auto layouts = e->createNewChildElement("LAYOUT");
		layouts->addChildElement(createBusLayoutXml(layout, true));
		layouts->addChildElement(createBusLayoutXml(layout, false));

		return e;
	}

	jassertfalse;
	return nullptr;
}

void PluginGraph::createNodeFromXml(const XmlElement& xml)
{
	PluginDescription pd;

	for (auto* e : xml.getChildIterator())
	{
		if (pd.loadFromXml(*e))
			break;
	}

	auto createInstanceWithFallback = [&]() -> std::unique_ptr<AudioPluginInstance>
	{
		auto createInstance = [this](const PluginDescription& description)
		    -> std::unique_ptr<AudioPluginInstance>
		{
			String errorMessage;

			auto localDpiDisabler = makeDPIAwarenessDisablerForPlugin(description);

			auto instance = formatManager.createPluginInstance(description,
			                                                   graph.getSampleRate(),
			                                                   graph.getBlockSize(), errorMessage);

			return instance;
		};

		if (auto instance = createInstance(pd))
			return instance;

		const auto allFormats = formatManager.getFormats();
		const auto matchingFormat =
		    std::find_if(allFormats.begin(), allFormats.end(), [&](const AudioPluginFormat* f)
		                 { return f->getName() == pd.pluginFormatName; });

		if (matchingFormat == allFormats.end())
			return nullptr;

		const auto plugins = knownPlugins.getTypesForFormat(**matchingFormat);
		const auto matchingPlugin =
		    std::find_if(plugins.begin(), plugins.end(), [&](const PluginDescription& desc)
		                 { return pd.uniqueId == desc.uniqueId; });

		if (matchingPlugin == plugins.end())
			return nullptr;

		return createInstance(*matchingPlugin);
	};

	if (auto instance = createInstanceWithFallback())
	{
		if (auto* layoutEntity = xml.getChildByName("LAYOUT"))
		{
			auto layout = instance->getBusesLayout();

			readBusLayoutFromXml(layout, *instance, *layoutEntity, true);
			readBusLayoutFromXml(layout, *instance, *layoutEntity, false);

			instance->setBusesLayout(layout);
		}

		if (auto node =
		        graph.addNode(std::move(instance), NodeID((uint32)xml.getIntAttribute("uid"))))
		{
			if (auto* state = xml.getChildByName("STATE"))
			{
				MemoryBlock m;
				m.fromBase64Encoding(state->getAllSubText());

				node->getProcessor()->setStateInformation(m.getData(), (int)m.getSize());
			}

			node->properties.set("x", xml.getDoubleAttribute("x"));
			node->properties.set("y", xml.getDoubleAttribute("y"));

			for (int i = 0; i < proto::PluginWindowType_ARRAYSIZE; ++i)
			{
				auto type = (PluginWindow::Type)i;

				if (xml.hasAttribute(PluginWindow::getOpenProp(type)))
				{
					node->properties.set(PluginWindow::getLastXProp(type),
					                     xml.getIntAttribute(PluginWindow::getLastXProp(type)));
					node->properties.set(PluginWindow::getLastYProp(type),
					                     xml.getIntAttribute(PluginWindow::getLastYProp(type)));
					node->properties.set(PluginWindow::getOpenProp(type),
					                     xml.getIntAttribute(PluginWindow::getOpenProp(type)));

					if (node->properties[PluginWindow::getOpenProp(type)])
					{
						jassert(node->getProcessor() != nullptr);

						if (auto w = getOrCreateWindowFor(node, type))
							w->toFront(true);
					}
				}
			}
		}
	}
}

static GraphIOEndpoint ioEndpointFromXml(const XmlElement& e)
{
	GraphIOEndpoint endpoint;
	endpoint.id = Uuid(e.getStringAttribute("id"));
	endpoint.name = e.getStringAttribute("name");
	// the obsolete "channels" attribute of older files is ignored

	return endpoint;
}

std::unique_ptr<XmlElement> PluginGraph::createXml() const
{
	auto xml = std::make_unique<XmlElement>("FILTERGRAPH");

	for (auto* node : graph.getNodes())
	{
		// Global I/O nodes are recreated on load from the <IO> uids below,
		// not stored as regular FILTER nodes.
		if (dynamic_cast<AudioProcessorGraph::AudioGraphIOProcessor*>(node->getProcessor()) != nullptr)
			continue;

		xml->addChildElement(createNodeXml(node));
	}

	for (auto& connection : graph.getConnections())
	{
		auto e = xml->createNewChildElement("CONNECTION");

		e->setAttribute("srcFilter", (int)connection.source.nodeID.uid);
		e->setAttribute("srcChannel", connection.source.channelIndex);
		e->setAttribute("dstFilter", (int)connection.destination.nodeID.uid);
		e->setAttribute("dstChannel", connection.destination.channelIndex);
	}

	{
		auto* io = xml->createNewChildElement("IO");

		// the global I/O nodes are not stored as regular nodes; remember
		// their uids so saved connections via them survive a load
		for (auto* node : graph.getNodes())
			if (const auto* g = dynamic_cast<AudioProcessorGraph::AudioGraphIOProcessor*>(node->getProcessor()))
			{
				switch (g->getType())
				{
					case AudioProcessorGraph::AudioGraphIOProcessor::audioInputNode:
						io->setAttribute("audioInputNode", (int)node->nodeID.uid);
						break;
					case AudioProcessorGraph::AudioGraphIOProcessor::midiInputNode:
						io->setAttribute("midiInputNode", (int)node->nodeID.uid);
						break;
					case AudioProcessorGraph::AudioGraphIOProcessor::audioOutputNode:
						io->setAttribute("audioOutputNode", (int)node->nodeID.uid);
						break;
					case AudioProcessorGraph::AudioGraphIOProcessor::midiOutputNode:
						io->setAttribute("midiOutputNode", (int)node->nodeID.uid);
						break;
				}
			}

		for (const auto& e : inputs)
		{
			auto* el = io->createNewChildElement("INPUT");
			el->setAttribute("id", e.id.toString());
			el->setAttribute("name", e.name);
		}

		for (const auto& e : outputs)
		{
			auto* el = io->createNewChildElement("OUTPUT");
			el->setAttribute("id", e.id.toString());
			el->setAttribute("name", e.name);
		}
	}

	return xml;
}

void PluginGraph::restoreFromXml(const XmlElement& xml)
{
	clear();

	inputs.clear();
	outputs.clear();

	auto* io = xml.getChildByName("IO");

	if (io != nullptr)
	{
		for (auto* e : io->getChildWithTagNameIterator("INPUT"))
			inputs.push_back(ioEndpointFromXml(*e));

		for (auto* e : io->getChildWithTagNameIterator("OUTPUT"))
			outputs.push_back(ioEndpointFromXml(*e));
	}

	if (inputs.empty() && outputs.empty())
		seedDefaultIO();

	// Global I/O nodes are not stored as regular nodes anymore; recreate
	// them reusing the saved uids so saved connections via them survive a
	// load. Older files stored them as FILTER nodes instead of <IO>
	// attributes, so fall back to the uid found among those FILTERs.
	// A FILTER whose PLUGIN is one of the IO names must be skipped below,
	// otherwise it would create a second node of the same type.
	const auto ioTypeForFilter =
	    [](const XmlElement& filter) -> std::optional<AudioProcessorGraph::AudioGraphIOProcessor::IODeviceType>
	    {
		    for (auto* e : filter.getChildIterator())
			    if (e->getTagName() == "PLUGIN")
			    {
				    if (e->getStringAttribute("name") == "Audio Input")
					    return AudioProcessorGraph::AudioGraphIOProcessor::audioInputNode;
				    if (e->getStringAttribute("name") == "MIDI Input")
					    return AudioProcessorGraph::AudioGraphIOProcessor::midiInputNode;
				    if (e->getStringAttribute("name") == "Audio Output")
					    return AudioProcessorGraph::AudioGraphIOProcessor::audioOutputNode;
				    if (e->getStringAttribute("name") == "MIDI Output")
					    return AudioProcessorGraph::AudioGraphIOProcessor::midiOutputNode;
			    }

		    return std::nullopt;
	    };

	std::map<AudioProcessorGraph::AudioGraphIOProcessor::IODeviceType, int> legacyUids;
	for (auto* e : xml.getChildWithTagNameIterator("FILTER"))
		if (auto type = ioTypeForFilter(*e))
			legacyUids[*type] = e->getIntAttribute("uid");

	const auto addGlobalNode =
	    [this, io, &legacyUids](AudioProcessorGraph::AudioGraphIOProcessor::IODeviceType type,
	                            const String& attribute)
	    {
		    int uid = 0;
		    if (io != nullptr)
			    uid = io->getIntAttribute(attribute);
		    if (uid <= 0)
		    {
			    const auto it = legacyUids.find(type);
			    if (it != legacyUids.end() && it->second > 0)
				    uid = it->second;
		    }

		    addGlobalIONode(type, uid > 0 ? std::optional<NodeID>{NodeID{(uint32)uid}}
			                              : std::optional<NodeID>{});
	    };

	addGlobalNode(AudioProcessorGraph::AudioGraphIOProcessor::audioInputNode, "audioInputNode");
	addGlobalNode(AudioProcessorGraph::AudioGraphIOProcessor::midiInputNode, "midiInputNode");
	addGlobalNode(AudioProcessorGraph::AudioGraphIOProcessor::audioOutputNode, "audioOutputNode");
	addGlobalNode(AudioProcessorGraph::AudioGraphIOProcessor::midiOutputNode, "midiOutputNode");

	for (auto* e : xml.getChildWithTagNameIterator("FILTER"))
	{
		if (ioTypeForFilter(*e).has_value())
			continue;

		createNodeFromXml(*e);
		changed();
	}

	for (auto* e : xml.getChildWithTagNameIterator("CONNECTION"))
	{
		graph.addConnection(
		    {{NodeID((uint32)e->getIntAttribute("srcFilter")), e->getIntAttribute("srcChannel")},
		     {NodeID((uint32)e->getIntAttribute("dstFilter")), e->getIntAttribute("dstChannel")}});
	}

	graph.removeIllegalConnections();

	// The global nodes were created after the (possible) seed/notify above,
	// so re-sync now that they exist: JackAudioEngine must apply the layout
	// to them and rebuild the render sequence, otherwise connections to
	// them are illegal (0 channels) and no audio passes.
	notifyIOChanged();
}

File PluginGraph::getDefaultGraphDocumentOnMobile()
{
	auto persistantStorageLocation = File::getSpecialLocation(File::userApplicationDataDirectory);
	return persistantStorageLocation.getChildFile("state.filtergraph");
}
