#pragma once

#include "Common.h"
#include "PluginGraphMirror.h"
#include "JackGraphMirror.h"

#include "EffectBoxRPC.grpc.pb.h"

#include <QThread>

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

class QProcess;

/** Engine-side settings fetched once after connecting. */
struct EngineSettings
{
	bool doublePrecision = false;
	bool autoScalePluginWindows = false;
};

/**
 * Talks to the engine process: spawns it, keeps the socket, and pumps the
 * event stream on a worker thread, dispatching state changes onto the GUI
 * thread.
 */
class EngineClient final : public QThread
{
	Q_OBJECT
public:
	EngineClient();
	~EngineClient() override;

	/** Spawns the engine next to the running executable and connects to it. */
	bool launch();
	void stop();

	bool isConnected() const noexcept;

	//==========================================================================
	// Graph document
	void newGraph();
	bool loadGraph(const QString& path, QString& error);
	bool saveGraph(const QString& path, QString& error);
	void clearGraph();
	EngineSettings getSettings();

	//==========================================================================
	// Engine options
	void setDoublePrecision(bool enabled);
	void setAutoScalePluginWindows(bool enabled);

	/** Asks the engine to scan the plug-in directories.

	    Returns 0 if the engine couldn't be reached, 1 if the scan was
	    started, 2 if a scan is already in progress. */
	int scanPlugins();

	//==========================================================================
	// Graph topology
	void addPlugin(const proto::PluginDescription& plugin, double x, double y);
	void removeNode(std::uint32_t uid);
	void disconnectNode(std::uint32_t uid);
	void addConnection(const proto::Connection& connection);
	void removeConnection(const proto::Connection& connection);
	void setNodePosition(std::uint32_t uid, double x, double y);

	//==========================================================================
	// IO endpoints
	void addIOEndpoint(const QString& name, bool isInput);
	void removeIOEndpoint(const QString& id, bool isInput);
	void setIOEndpointName(const QString& id, const QString& name, bool isInput);

	//==========================================================================
	// Plugin windows
	void openPluginWindow(std::uint32_t uid, int windowType);
	void closeAllPluginWindows();

	//==========================================================================
	// Misc
	void toggleBypass(std::uint32_t uid);
	bool savePluginState(std::uint32_t uid, QString& outBase64);
	void loadPluginState(std::uint32_t uid, const QString& base64);

	PluginGraphMirror& pluginGraphMirror();
	JackGraphMirror& jackGraphMirror();
	std::vector<proto::PluginDescription>& plugins();

	//==========================================================================
	// JACK routing
	void connectJackPorts(const QString& source, const QString& destination);
	void disconnectJackPorts(const QString& source, const QString& destination);

signals:
	/** Emitted once the event stream is up and the initial
	    plugin list and graph snapshot have been applied. */
	void engineConnected();

	/** Emitted after the engine's plugin list has changed. */
	void pluginListChanged();

	/** Emitted when the engine failed to create a plugin. */
	void pluginCreateFailed(const QString& name, const QString& formatName, const QString& error);

	/** Emitted when the event stream ended on its own. */
	void engineLost();

private:
	void run() override;

	// Serves the event stream and fetches the initial state. Returns false if
	// the socket file turned out to be stale (a leftover of a dead engine that
	// never answers), so the caller can wait and re-probe.
	bool pumpEvents();

	void handleEvent(proto::EngineEvent event);
	void notifyEngineLost();

	// Posts fn onto the GUI thread, guarded against a destroyed client.
	void toGuiThread(std::function<void()> fn);

	std::unique_ptr<QProcess> _engineProcess;
	std::shared_ptr<grpc::Channel> _channel;
	std::unique_ptr<proto::Engine::Stub> _stub;
	std::unique_ptr<grpc::ClientContext> _eventsContext;
	std::atomic<bool> _connected{false};

	// flipped off in the destructor so GUI-thread callbacks queued during
	// shutdown don't touch a destroyed client
	std::shared_ptr<bool> _alive = std::make_shared<bool>(true);

	PluginGraphMirror _pluginMirror;
	JackGraphMirror _jackMirror;
	std::vector<proto::PluginDescription> _plugins;
};
