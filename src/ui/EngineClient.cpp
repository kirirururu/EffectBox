#include "EngineClient.h"

#include <grpcpp/create_channel.h>

#include <QCoreApplication>
#include <QFileInfo>
#include <QMetaObject>
#include <QProcess>

EngineClient::EngineClient()
    : _channel(grpc::CreateChannel("unix:" + getSocketPath(), grpc::InsecureChannelCredentials()))
{
	_stub = proto::Engine::NewStub(_channel);
}

EngineClient::~EngineClient()
{
	stop();
}

bool EngineClient::launch()
{
	const QString enginePath = QCoreApplication::applicationDirPath() + "/EffectBoxEngine";

	if (!QFileInfo(enginePath).isExecutable())
		return false;

	_engineProcess = std::make_unique<QProcess>(this);

	// Forward the engine's console output to ours.
	_engineProcess->setProcessChannelMode(QProcess::ForwardedChannels);

	_engineProcess->start(enginePath);
	if (!_engineProcess->waitForStarted(1000))
		return false;

	start();
	return true;
}

void EngineClient::stop()
{
	_connected = false;

	// Cancel the event stream so the pump thread unblocks from Read(); this
	// works whether the engine is our child process or an external one.
	if (_eventsContext != nullptr)
		_eventsContext->TryCancel();

	// Kill the engine we started so its socket goes away.
	if (_engineProcess != nullptr && _engineProcess->state() == QProcess::Running)
	{
		_engineProcess->terminate();
		_engineProcess->waitForFinished(5000);
	}

	requestInterruption();
	wait(2000);
	*_alive = false;
}

bool EngineClient::isConnected() const noexcept
{
	return _connected;
}

//==============================================================================
void EngineClient::newGraph()
{
	grpc::ClientContext context;

	proto::NewGraphRequest request;
	proto::NewGraphResponse response;
	_stub->NewGraph(&context, request, &response);
}

bool EngineClient::loadGraph(const QString& path, QString& error)
{
	grpc::ClientContext context;

	proto::LoadGraphRequest request;
	request.set_file(path.toStdString());

	proto::LoadGraphResponse response;

	if (!_stub->LoadGraph(&context, request, &response).ok())
	{
		error = "Couldn't reach the engine";
		return false;
	}

	if (!response.ok())
	{
		error = QString::fromStdString(response.error());
		return false;
	}

	return true;
}

bool EngineClient::saveGraph(const QString& path, QString& error)
{
	grpc::ClientContext context;

	proto::SaveGraphRequest request;
	request.set_file(path.toStdString());

	proto::SaveGraphResponse response;

	if (!_stub->SaveGraph(&context, request, &response).ok())
	{
		error = "Couldn't reach the engine";
		return false;
	}

	if (!response.ok())
	{
		error = QString::fromStdString(response.error());
		return false;
	}

	return true;
}

void EngineClient::clearGraph()
{
	grpc::ClientContext context;

	proto::ClearGraphRequest request;
	proto::ClearGraphResponse response;
	_stub->ClearGraph(&context, request, &response);
}

EngineSettings EngineClient::getSettings()
{
	grpc::ClientContext context;

	proto::GetSettingsRequest request;
	proto::GetSettingsResponse response;
	_stub->GetSettings(&context, request, &response);

	EngineSettings settings;
	settings.doublePrecision = response.double_precision();
	settings.autoScalePluginWindows = response.auto_scale_plugin_windows();
	return settings;
}

//==============================================================================
void EngineClient::setDoublePrecision(bool enabled)
{
	grpc::ClientContext context;

	proto::SetDoublePrecisionRequest request;
	request.set_enabled(enabled);

	proto::SetDoublePrecisionResponse response;
	_stub->SetDoublePrecision(&context, request, &response);
}

void EngineClient::setAutoScalePluginWindows(bool enabled)
{
	grpc::ClientContext context;

	proto::SetAutoScalePluginWindowsRequest request;
	request.set_enabled(enabled);

	proto::SetAutoScalePluginWindowsResponse response;
	_stub->SetAutoScalePluginWindows(&context, request, &response);
}

int EngineClient::scanPlugins()
{
	grpc::ClientContext context;

	proto::ScanPluginsRequest request;
	proto::ScanPluginsResponse response;

	if (!_stub->ScanPlugins(&context, request, &response).ok())
		return 0;

	return response.ok() ? 1 : 2;
}

//==============================================================================
void EngineClient::addPlugin(const proto::PluginDescription& plugin, double x, double y)
{
	grpc::ClientContext context;

	proto::AddPluginRequest request;
	request.set_identifier_string(plugin.identifier_string());
	request.set_x(x);
	request.set_y(y);

	proto::AddPluginResponse response;
	_stub->AddPlugin(&context, request, &response);
}

void EngineClient::removeNode(std::uint32_t uid)
{
	grpc::ClientContext context;

	proto::RemoveNodeRequest request;
	request.set_node_id(static_cast<int32_t>(uid));

	proto::RemoveNodeResponse response;
	_stub->RemoveNode(&context, request, &response);
}

void EngineClient::disconnectNode(std::uint32_t uid)
{
	grpc::ClientContext context;

	proto::DisconnectNodeRequest request;
	request.set_node_id(static_cast<int32_t>(uid));

	proto::DisconnectNodeResponse response;
	_stub->DisconnectNode(&context, request, &response);
}

void EngineClient::addConnection(const proto::Connection& connection)
{
	grpc::ClientContext context;

	proto::AddConnectionRequest request;
	*request.mutable_connection() = connection;

	proto::AddConnectionResponse response;
	_stub->AddConnection(&context, request, &response);
}

void EngineClient::removeConnection(const proto::Connection& connection)
{
	grpc::ClientContext context;

	proto::RemoveConnectionRequest request;
	*request.mutable_connection() = connection;

	proto::RemoveConnectionResponse response;
	_stub->RemoveConnection(&context, request, &response);
}

void EngineClient::setNodePosition(std::uint32_t uid, double x, double y)
{
	grpc::ClientContext context;

	proto::SetNodePositionRequest request;
	request.set_node_id(uid);
	request.set_x(x);
	request.set_y(y);

	proto::SetNodePositionResponse response;
	_stub->SetNodePosition(&context, request, &response);
}

void EngineClient::addIOEndpoint(const QString& name, bool isInput)
{
	grpc::ClientContext context;

	proto::AddIOEndpointRequest request;
	request.set_name(name.toStdString());
	request.set_is_input(isInput);

	proto::AddIOEndpointResponse response;
	_stub->AddIOEndpoint(&context, request, &response);
}

void EngineClient::removeIOEndpoint(const QString& id, bool isInput)
{
	grpc::ClientContext context;

	proto::RemoveIOEndpointRequest request;
	request.set_endpoint_id(id.toStdString());
	request.set_is_input(isInput);

	proto::RemoveIOEndpointResponse response;
	_stub->RemoveIOEndpoint(&context, request, &response);
}

void EngineClient::setIOEndpointName(const QString& id, const QString& name, bool isInput)
{
	grpc::ClientContext context;

	proto::SetIOEndpointNameRequest request;
	request.set_endpoint_id(id.toStdString());
	request.set_name(name.toStdString());
	request.set_is_input(isInput);

	proto::SetIOEndpointNameResponse response;
	_stub->SetIOEndpointName(&context, request, &response);
}

void EngineClient::openPluginWindow(std::uint32_t uid, int windowType)
{
	grpc::ClientContext context;

	proto::OpenPluginWindowRequest request;
	request.set_node_id(uid);
	request.set_type(static_cast<proto::PluginWindowType>(windowType));

	proto::OpenPluginWindowResponse response;
	_stub->OpenPluginWindow(&context, request, &response);
}

void EngineClient::closeAllPluginWindows()
{
	grpc::ClientContext context;

	proto::CloseAllPluginWindowsRequest request;
	proto::CloseAllPluginWindowsResponse response;
	_stub->CloseAllPluginWindows(&context, request, &response);
}

void EngineClient::toggleBypass(std::uint32_t uid)
{
	grpc::ClientContext context;

	proto::ToggleBypassRequest request;
	request.set_node_id(uid);

	proto::ToggleBypassResponse response;
	_stub->ToggleBypass(&context, request, &response);
}

bool EngineClient::savePluginState(std::uint32_t uid, QString& outBase64)
{
	grpc::ClientContext context;

	proto::SavePluginStateRequest request;
	request.set_node_id(uid);

	proto::SavePluginStateResponse response;

	if (!_stub->SavePluginState(&context, request, &response).ok())
		return false;

	outBase64 = QString::fromStdString(response.data_base64());
	return true;
}

void EngineClient::loadPluginState(std::uint32_t uid, const QString& base64)
{
	grpc::ClientContext context;

	proto::LoadPluginStateRequest request;
	request.set_node_id(uid);
	request.set_data_base64(base64.toStdString());

	proto::LoadPluginStateResponse response;
	_stub->LoadPluginState(&context, request, &response);
}

PluginGraphMirror& EngineClient::pluginGraphMirror()
{
	return _pluginMirror;
}

JackGraphMirror& EngineClient::jackGraphMirror()
{
	return _jackMirror;
}

void EngineClient::connectJackPorts(const QString& source, const QString& destination)
{
	grpc::ClientContext context;

	proto::ConnectJackPortsRequest request;
	request.set_source(source.toStdString());
	request.set_destination(destination.toStdString());

	proto::ConnectJackPortsResponse response;
	_stub->ConnectJackPorts(&context, request, &response);
}

void EngineClient::disconnectJackPorts(const QString& source, const QString& destination)
{
	grpc::ClientContext context;

	proto::DisconnectJackPortsRequest request;
	request.set_source(source.toStdString());
	request.set_destination(destination.toStdString());

	proto::DisconnectJackPortsResponse response;
	_stub->DisconnectJackPorts(&context, request, &response);
}

std::vector<proto::PluginDescription>& EngineClient::plugins()
{
	return _plugins;
}

void EngineClient::run()
{
	// The socket file appears once the engine's gRPC server is up
	// (a socket is not a regular file, so use QFileInfo::exists(), not isFile()).
	const QString socketPath = QString::fromStdString(getSocketPath());

	while (!isInterruptionRequested())
	{
		while (!isInterruptionRequested() && !QFileInfo(socketPath).exists())
			msleep(50);

		if (isInterruptionRequested())
			return;

		if (pumpEvents())
			return; // served a real connection (or are shutting down)

		// Stale socket: the file exists but no live engine answers. Do not
		// delete it -- the starting engine clears and re-creates its own
		// socket, so deleting here would race with it. Just wait and re-probe.
		msleep(100);
	}
}

bool EngineClient::pumpEvents()
{
	_eventsContext = std::make_unique<grpc::ClientContext>();
	proto::GetEventsRequest request;
	auto reader = _stub->GetEvents(_eventsContext.get(), request);

	// Fetch the initial state explicitly; the event stream only carries
	// subsequent changes. The plug-in list call doubles as a liveness probe:
	// a real engine behind the socket must answer, so a failure here means the
	// file is stale (left over from a dead engine) and should be re-probed.
	{
		grpc::ClientContext context;

		proto::GetPluginListRequest listRequest;
		proto::GetPluginListResponse listResponse;

		const auto listStatus = _stub->GetPluginList(&context, listRequest, &listResponse);

		if (!listStatus.ok())
		{
			_eventsContext->TryCancel();
			_eventsContext = nullptr;
			return false;
		}

		auto plugins = std::vector<proto::PluginDescription>(listResponse.plugins().begin(),
		                                                     listResponse.plugins().end());

		toGuiThread([this, plugins = std::move(plugins)] { _plugins = std::move(plugins); });

		// A ClientContext is single-use, so take a fresh one for the snapshot.
		grpc::ClientContext snapshotContext;
		proto::GetGraphSnapshotRequest snapshotRequest;
		proto::GetGraphSnapshotResponse snapshotResponse;

		if (_stub->GetGraphSnapshot(&snapshotContext, snapshotRequest, &snapshotResponse).ok())
		{
			auto snapshot = std::move(*snapshotResponse.mutable_snapshot());

			toGuiThread([this, snapshot = std::move(snapshot)]
			            { _pluginMirror.applySnapshot(std::move(snapshot)); });
		}

		// A fresh context for the JACK snapshot, same as for the graph one.
		grpc::ClientContext jackContext;
		proto::GetJackGraphSnapshotRequest jackRequest;
		proto::GetJackGraphSnapshotResponse jackResponse;

		if (_stub->GetJackGraphSnapshot(&jackContext, jackRequest, &jackResponse).ok())
		{
			auto snapshot = std::move(*jackResponse.mutable_snapshot());

			toGuiThread([this, snapshot = std::move(snapshot)]
			            { _jackMirror.applySnapshot(std::move(snapshot)); });
		}
	}

	toGuiThread([this] { emit engineConnected(); });

	proto::EngineEvent event;

	while (!isInterruptionRequested() && reader->Read(&event))
	{
		_connected = true;

		const auto copy = std::move(event);
		toGuiThread([this, copy] { handleEvent(copy); });
	}

	if (isInterruptionRequested())
		return true; // shutting down, the stream was cancelled by us

	// The stream ended on its own: the engine is gone.
	notifyEngineLost();
	return true;
}

void EngineClient::handleEvent(proto::EngineEvent event)
{
	switch (event.event_case())
	{
	case proto::EngineEvent::kPluginGraphChanged:
		_pluginMirror.applySnapshot(event.plugin_graph_changed().snapshot());
		break;

	case proto::EngineEvent::kPluginListChanged:
		_plugins.assign(event.plugin_list_changed().plugins().begin(),
		                event.plugin_list_changed().plugins().end());
		emit pluginListChanged();
		break;

	case proto::EngineEvent::kPluginCreateFailed:
	{
		const auto& failed = event.plugin_create_failed();
		emit pluginCreateFailed(QString::fromStdString(failed.plugin()),
		                        QString::fromStdString(failed.format_name()),
		                        QString::fromStdString(failed.error()));
		break;
	}

	case proto::EngineEvent::kJackGraphChanged:
		_jackMirror.applySnapshot(event.jack_graph_changed().snapshot());
		break;

	default:
		break;
	}
}

void EngineClient::notifyEngineLost()
{
	_connected = false;
	toGuiThread([this] { emit engineLost(); });
}

void EngineClient::toGuiThread(std::function<void()> fn)
{
	QMetaObject::invokeMethod(
	    this,
	    [alive = _alive, fn = std::move(fn)]
	    {
		    if (*alive)
			    fn();
	    },
	    Qt::QueuedConnection);
}
