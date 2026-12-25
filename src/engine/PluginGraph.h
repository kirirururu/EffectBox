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

#pragma once

#include "Common.h"
#include "PluginWindow.h"

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_extra/juce_gui_extra.h>

#include <functional>
#include <map>
#include <optional>

using namespace juce;

//==============================================================================
/**
    A single mono input or output endpoint of a plugin graph.

    Each endpoint has a unique identifier (generated automatically when the
    endpoint is created) and a display name. For stereo, add two separate
    endpoints (e.g. "L" and "R").
*/
struct GraphIOEndpoint
{
	GraphIOEndpoint() = default;

	Uuid id;
	String name;
};

//==============================================================================
/**
    A collection of plugins and some connections between them.
*/
class PluginGraph final : public FileBasedDocument, public AudioProcessorListener, private ChangeListener
{
public:
	//==============================================================================
	PluginGraph(AudioPluginFormatManager&, KnownPluginList&);
	~PluginGraph() override;

	//==============================================================================
	using NodeID = AudioProcessorGraph::NodeID;

	void addPlugin(const String& identifierString, Point<double>);
	void addPlugin(const PluginDescription&, Point<double>);

	AudioProcessorGraph::Node::Ptr getNodeForName(const String& name) const;

	void setNodePosition(NodeID, Point<double>);
	Point<double> getNodePosition(NodeID) const;

	//==============================================================================
	/** Adds a new mono input or output endpoint with a freshly generated UUID. */
	Uuid addIOEndpoint(const String& name, bool isInput);
	void removeIOEndpoint(const Uuid& id, bool isInput);
	void setIOEndpointName(const Uuid& id, const String& name, bool isInput);
	GraphIOEndpoint* findIOEndpoint(const Uuid& id, bool isInput);
	int indexOfIOEndpoint(const Uuid& id, bool isInput);

	//==============================================================================
	void clear();

	/** Creates the global AudioGraphIOProcessor nodes (audio/MIDI input and
	    output) synchronously if they are missing. Without them the global
	    input/output endpoints in the UI have no engine-side node to connect
	    to, so connections from them are rejected and no audio reaches a
	    plugin. Idempotent: existing nodes are kept. */
	void ensureGlobalIONodes();

	/** Adds the default mono input/output endpoints (used before the first
	    document is created). */
	void seedDefaultIO();

	PluginWindow* getOrCreateWindowFor(AudioProcessorGraph::Node*, PluginWindow::Type);
	// void closeCurrentlyOpenWindowsFor (AudioProcessorGraph::NodeID);
	bool closeAnyOpenPluginWindows();

	//==============================================================================
	void audioProcessorParameterChanged(AudioProcessor*, int, float) override { }
	void audioProcessorChanged(AudioProcessor*, const ChangeDetails&) override { changed(); }

	//==============================================================================
	std::unique_ptr<XmlElement> createXml() const;
	void restoreFromXml(const XmlElement&);

	//==============================================================================
	void newDocument();

	static File getDefaultGraphDocumentOnMobile();

	void changeListenerCallback(ChangeBroadcaster*) override;

	//==============================================================================
	AudioProcessorGraph graph;

	//==============================================================================
	/** The system inputs and outputs of the graph, in display order. */
	std::vector<GraphIOEndpoint> inputs;
	std::vector<GraphIOEndpoint> outputs;

	/** Called (message thread) when async plugin instantiation fails. */
	std::function<void(const PluginDescription&, const String&)> onPluginCreateFailed;

	/** Called (message thread) when the IO endpoints have been added, removed
	    or renamed, so the host can re-sync its own IO representation. */
	std::function<void()> onIOChanged;

protected:
	String getDocumentTitle() override;
	Result loadDocument(const File& file) override;
	Result saveDocument(const File& file) override;
	File getLastDocumentOpened() override;
	void setLastDocumentOpened(const File& file) override;

private:
	//==============================================================================
	AudioPluginFormatManager& formatManager;
	KnownPluginList& knownPlugins;
	OwnedArray<PluginWindow> activePluginWindows;

	NodeID lastUID;
	NodeID getNextUID() noexcept;

	bool hasGlobalIONode(AudioProcessorGraph::AudioGraphIOProcessor::IODeviceType type) const;
	void addGlobalIONode(AudioProcessorGraph::AudioGraphIOProcessor::IODeviceType type,
	                     std::optional<NodeID> nodeID = {});
	void createNodeFromXml(const XmlElement&);
	void addPluginCallback(std::unique_ptr<AudioPluginInstance>,
	                       const String& error,
	                       Point<double> pos,
	                       const PluginDescription& description);

	//==============================================================================
	std::vector<GraphIOEndpoint>& ioVector(bool isInput) { return isInput ? inputs : outputs; }
	const std::vector<GraphIOEndpoint>& ioVector(bool isInput) const
	{
		return isInput ? inputs : outputs;
	}
	void notifyIOChanged()
	{
		if (onIOChanged != nullptr)
			onIOChanged();
	}

	static constexpr int defaultNumIOEndpoints = 2;

	JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(PluginGraph)
};
