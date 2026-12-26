#include "PluginGraphEditor.h"

#include <QNodeFlow/GlobalNodeItem.h>
#include <QNodeFlow/NodeItem.h>
#include <QNodeFlow/NodeView.h>
#include <QNodeFlow/PortItem.h>

#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QMenu>
#include <QMessageBox>
#include <QMimeData>
#include <QRandomGenerator>
#include <QVBoxLayout>

#include <algorithm>

using QNodeFlow::NodeItem;
using QNodeFlow::NodeView;

namespace {
constexpr double CANVAS_WIDTH = 1920.0;
constexpr double CANVAS_HEIGHT = 1080.0;
constexpr std::uint32_t GLOBAL_INPUT_UID = 0;
constexpr std::uint32_t GLOBAL_OUTPUT_UID = 0xFFFFFFFFu;
constexpr int MIDI_CHANNEL = 255;
} // namespace

PluginGraphEditor::PluginGraphEditor(EngineClient& c, QWidget* parent)
    : QWidget(parent), _client(c), _view(NodeView::create<std::uint32_t>(this))
{
	auto* layout = new QVBoxLayout(this);
	layout->setContentsMargins(0, 0, 0, 0);
	layout->addWidget(_view);

	_view->setCanvasSize(CANVAS_WIDTH, CANVAS_HEIGHT);
	setAcceptDrops(true);

	// The mouse release on the viewport ends a node drag.
	_view->viewport()->installEventFilter(this);

	// clang-format off
	connect(_view, &NodeView::nodeAdded, this, &PluginGraphEditor::onNodeAdded);
	connect(_view, &NodeView::nodeRemoved, this, &PluginGraphEditor::onNodeRemoved);

	connect(_view, &NodeView::connectionAdded, this, &PluginGraphEditor::onConnectionAdded);
	connect(_view, &NodeView::connectionRemoved, this, &PluginGraphEditor::onConnectionRemoved);

	connect(_view, &NodeView::nodeDoubleClicked, this, &PluginGraphEditor::onNodeDoubleClicked);
	connect(_view, &NodeView::nodeContextMenuRequested, this, &PluginGraphEditor::onNodeContextMenuRequested);

	connect(&_client.pluginGraphMirror(), &PluginGraphMirror::changed, this, &PluginGraphEditor::syncWithMirror);
	// clang-format on

	syncWithMirror();
}

void PluginGraphEditor::createPlugin(const proto::PluginDescription& plugin, const QPointF& scenePosition)
{
	_client.addPlugin(plugin, scenePosition.x() / CANVAS_WIDTH, scenePosition.y() / CANVAS_HEIGHT);
}

QPointF PluginGraphEditor::randomVisibleScenePosition() const
{
	const auto center = _view->mapToScene(_view->viewport()->rect().center());
	const auto dx = static_cast<double>(QRandomGenerator::global()->bounded(600)) - 300.0;
	const auto dy = static_cast<double>(QRandomGenerator::global()->bounded(300)) - 150.0;
	return center + QPointF(dx, dy);
}

bool PluginGraphEditor::eventFilter(QObject* watched, QEvent* event)
{
	if (event->type() == QEvent::MouseButtonRelease)
		finishNodeDrag();

	return QWidget::eventFilter(watched, event);
}

void PluginGraphEditor::dragEnterEvent(QDragEnterEvent* event)
{
	if (event->mimeData()->hasUrls() && event->mimeData()->urls().size() == 1)
	{
		const auto& url = event->mimeData()->urls().first();
		if (url.isLocalFile() &&
		    QFileInfo(url.toLocalFile()).suffix() == QStringLiteral("filtergraph"))
			event->acceptProposedAction();
	}
}

void PluginGraphEditor::dropEvent(QDropEvent* event)
{
	if (event->mimeData()->hasUrls() && !event->mimeData()->urls().isEmpty())
	{
		const auto& url = event->mimeData()->urls().first();
		if (url.isLocalFile())
		{
			emit graphFileDropped(url.toLocalFile());
			event->acceptProposedAction();
		}
	}
}

void PluginGraphEditor::onNodeAdded(const QVariant& id)
{
	_viewNodes.append(id.toUInt());
}

void PluginGraphEditor::onNodeRemoved(const QVariant& id)
{
	const auto uid = id.toUInt();
	_viewNodes.removeOne(uid);
	if (!_syncing)
		_client.removeNode(uid);
}

void PluginGraphEditor::onConnectionAdded(const QVariant& sourceId,
                                    int sourcePort,
                                    const QVariant& destinationId,
                                    int destinationPort)
{
	const auto source = sourceId.toUInt();
	const auto destination = destinationId.toUInt();

	proto::Connection connection;
	connection.set_source_node(source);
	connection.set_source_channel(channelForPort(source, false, sourcePort));
	connection.set_destination_node(destination);
	connection.set_destination_channel(channelForPort(destination, true, destinationPort));

	if (_syncing)
	{
		_viewConnections.append(connection);
		return;
	}

	if (!validateConnection(connection))
	{
		_view->removeConnection(source, sourcePort, destination, destinationPort);
		QMessageBox::warning(this, tr("Connection refused"), tr("These ports cannot be connected."));
		return;
	}

	_viewConnections.append(connection);
	_client.addConnection(toEngineConnection(connection));
}

void PluginGraphEditor::onConnectionRemoved(const QVariant& sourceId,
                                      int sourcePort,
                                      const QVariant& destinationId,
                                      int destinationPort)
{
	const auto source = sourceId.toUInt();
	const auto destination = destinationId.toUInt();

	proto::Connection connection;
	connection.set_source_node(source);
	connection.set_source_channel(channelForPort(source, false, sourcePort));
	connection.set_destination_node(destination);
	connection.set_destination_channel(channelForPort(destination, true, destinationPort));

	if (const auto iter =
	        std::find_if(_viewConnections.begin(), _viewConnections.end(),
	                     [&connection](const auto& c) { return connectionEquals(c, connection); });
	    iter != _viewConnections.end())
		_viewConnections.erase(iter);

	if (!_syncing)
		_client.removeConnection(toEngineConnection(connection));
}

void PluginGraphEditor::onNodeDoubleClicked(const QVariant& id)
{
	_client.openPluginWindow(id.toUInt(), proto::PLUGIN_WINDOW_TYPE_NORMAL);
}

void PluginGraphEditor::onNodeContextMenuRequested(const QVariant& id, const QPoint& globalPosition)
{
	auto uid = id.toUInt();
	QMenu menu(this);

	menu.addAction(tr("Delete this filter"), [this, uid] { _client.removeNode(uid); });
	menu.addAction(tr("Disconnect all pins"), [this, uid] { _client.disconnectNode(uid); });
	menu.addAction(tr("Toggle Bypass"), [this, uid] { _client.toggleBypass(uid); });

	menu.addSeparator();

	menu.addAction(tr("Show plugin GUI"), [this, uid]
	               { _client.openPluginWindow(uid, (int)proto::PLUGIN_WINDOW_TYPE_NORMAL); });
	menu.addAction(tr("Show all programs"), [this, uid]
	               { _client.openPluginWindow(uid, (int)proto::PLUGIN_WINDOW_TYPE_PROGRAMS); });
	menu.addAction(tr("Show all parameters"), [this, uid]
	               { _client.openPluginWindow(uid, (int)proto::PLUGIN_WINDOW_TYPE_GENERIC); });
	menu.addAction(tr("Show debug log"), [this, uid]
	               { _client.openPluginWindow(uid, (int)proto::PLUGIN_WINDOW_TYPE_DEBUGGER); });

	menu.addSeparator();

	menu.addAction(tr("Configure Audio I/O"), [this, uid]
	               { _client.openPluginWindow(uid, (int)proto::PLUGIN_WINDOW_TYPE_AUDIO_IO); });

	menu.addAction(tr("Test state save/load"),
	               [this, uid]
	               {
		               QString state;
		               if (_client.savePluginState(uid, state))
			               _client.loadPluginState(uid, state);
	               });

	menu.addSeparator();

	menu.addAction(tr("Save plugin state"),
	               [this, uid]
	               {
		               const auto file =
		                   QFileDialog::getSaveFileName(this, tr("Save plugin state"));
		               if (file.isEmpty())
			               return;

		               QString state;
		               if (!_client.savePluginState(uid, state))
			               return;

		               const auto data = QByteArray::fromBase64(state.toLatin1());
		               if (auto out = QFile(file); out.open(QIODevice::WriteOnly))
			               out.write(data);
	               });

	menu.addAction(tr("Load plugin state"),
	               [this, uid]
	               {
		               const auto file =
		                   QFileDialog::getOpenFileName(this, tr("Load plugin state"));
		               if (file.isEmpty())
			               return;

		               if (auto in = QFile(file); in.open(QIODevice::ReadOnly))
			               _client.loadPluginState(uid, QString::fromLatin1(in.readAll().toBase64()));
	               });

	menu.exec(globalPosition);
}

void PluginGraphEditor::syncWithMirror()
{
	_syncing = true;
	syncNodes();
	syncGlobalEndpoints();
	syncConnections();
	_syncing = false;
}

void PluginGraphEditor::syncNodes()
{
	// Drop nodes that are gone from the mirror.
	for (int i = _viewNodes.size() - 1; i >= 0; --i)
		if (_client.pluginGraphMirror().findNode(_viewNodes[i]) == nullptr)
			_view->removeNode(_viewNodes[i]);

	for (const auto& node : _client.pluginGraphMirror().model().nodes())
	{
		// the global I/O nodes are rendered as the dedicated global in/out items
		if (node.is_io_node())
			continue;

		auto* item = _view->findNode(node.uid());
		const auto& info = node.processor();

		const int expectedIns = info.num_ins() + (info.accepts_midi() ? 1 : 0);
		const int expectedOuts = info.num_outs() + (info.produces_midi() ? 1 : 0);

		const auto labelsDiffer = [&]
		{
			for (int i = 0; i < info.num_ins(); ++i)
				if (item->inputPort(i)->name() != portLabel(info, true, i))
					return true;
			if (info.accepts_midi() && item->inputPort(info.num_ins())->name() != "MIDI")
				return true;

			for (int i = 0; i < info.num_outs(); ++i)
				if (item->outputPort(i)->name() != portLabel(info, false, i))
					return true;
			if (info.produces_midi() && item->outputPort(info.num_outs())->name() != "MIDI")
				return true;

			return false;
		};

		if (item != nullptr && (item->inputsCount() != expectedIns ||
		                        item->outputsCount() != expectedOuts || labelsDiffer()))
		{
			// The port set changed: rebuild the node on the next pass.
			_view->removeNode(node.uid());
			item = nullptr;
		}

		if (item == nullptr)
		{
			item = _view->addNode(node.uid(), nodeTitle(node));

			for (int i = 0; i < info.num_ins(); ++i)
				item->addInputPort(portLabel(info, true, i));
			if (info.accepts_midi())
				item->addInputPort("MIDI");

			for (int i = 0; i < info.num_outs(); ++i)
				item->addOutputPort(portLabel(info, false, i));
			if (info.produces_midi())
				item->addOutputPort("MIDI");

			connect(item, &NodeItem::positionChanged, this,
			        [this, uid = node.uid()] { nodePositionChanged(uid); });
		}

		if (node.uid() != _draggingUid)
			item->setPos(node.x() * CANVAS_WIDTH - item->width() / 2,
			             node.y() * CANVAS_HEIGHT - item->height() / 2);
	}
}

void PluginGraphEditor::syncGlobalEndpoints()
{
	const auto& model = _client.pluginGraphMirror().model();

	// System inputs: the global input node's output ports.
	const auto inputPortsDiffer = [&]
	{
		auto* node = _view->globalInputNode();
		if (node == nullptr || node->outputsCount() != (int)model.inputs().size())
			return true;

		for (int i = 0; i < node->outputsCount(); ++i)
			if (node->outputPort(i)->name() != QString::fromStdString(model.inputs()[i].name()))
				return true;

		return false;
	};

	if (inputPortsDiffer())
	{
		if (_view->globalInputNode() != nullptr)
			_view->removeGlobalInputNode();

		auto* node = _view->addGlobalInputNode(GLOBAL_INPUT_UID, "Inputs");
		for (const auto& endpoint : model.inputs())
			node->addOutputPort(QString::fromStdString(endpoint.name()));
	}

	// System outputs: the global output node's input ports.
	const auto outputPortsDiffer = [&]
	{
		auto* node = _view->globalOutputNode();
		if (node == nullptr || node->inputsCount() != (int)model.outputs().size())
			return true;

		for (int i = 0; i < node->inputsCount(); ++i)
			if (node->inputPort(i)->name() != QString::fromStdString(model.outputs()[i].name()))
				return true;

		return false;
	};

	if (outputPortsDiffer())
	{
		if (_view->globalOutputNode() != nullptr)
			_view->removeGlobalOutputNode();

		auto* node = _view->addGlobalOutputNode(GLOBAL_OUTPUT_UID, "Outputs");
		for (const auto& endpoint : model.outputs())
			node->addInputPort(QString::fromStdString(endpoint.name()));
	}
}

void PluginGraphEditor::syncConnections()
{
	const auto& model = _client.pluginGraphMirror().model();

	// Drop view connections that are gone from the mirror.
	//
	// Removing a connection from the view emits connectionRemoved, whose
	// handler (while _syncing) already takes it out of _viewConnections, so
	// only that bookkeeping happens here — a second removal would be a
	// double-erase.
	for (int i = _viewConnections.size() - 1; i >= 0; --i)
	{
		// copy: the handler below erases the list element out from under us
		const auto connection = _viewConnections[i];

		if (!_client.pluginGraphMirror().isConnected(toEngineConnection(connection)))
			_view->removeConnection(
			    connection.source_node(),
			    portIndexForChannel(connection.source_node(), false, connection.source_channel()),
			    connection.destination_node(),
			    portIndexForChannel(connection.destination_node(), true,
			                        connection.destination_channel()));
	}

	for (const auto& c : model.connections())
	{
		proto::Connection connection;
		connection.set_source_node(toViewNodeUid(c.source_node()));
		connection.set_source_channel(c.source_channel());
		connection.set_destination_node(toViewNodeUid(c.destination_node()));
		connection.set_destination_channel(c.destination_channel());

		if (findConnection(_viewConnections, connection))
			continue;

		_view->addConnection(
		    connection.source_node(),
		    portIndexForChannel(connection.source_node(), false, connection.source_channel()),
		    connection.destination_node(),
		    portIndexForChannel(connection.destination_node(), true,
		                        connection.destination_channel()));
	}
}

void PluginGraphEditor::nodePositionChanged(std::uint32_t uid)
{
	if (_syncing)
		return;

	_draggingUid = uid;

	const auto* node = _view->findNode(uid);
	if (node == nullptr)
		return;

	const auto center = node->pos() + QPointF(node->width() / 2, node->height() / 2);
	_client.pluginGraphMirror().setNodePositionLocal(uid, center.x() / CANVAS_WIDTH,
	                                           center.y() / CANVAS_HEIGHT);
}

void PluginGraphEditor::finishNodeDrag()
{
	if (_draggingUid == 0)
		return;

	const auto uid = _draggingUid;
	_draggingUid = 0;

	const auto* node = _view->findNode(uid);
	if (node == nullptr)
		return;

	const auto center = node->pos() + QPointF(node->width() / 2, node->height() / 2);
	_client.setNodePosition(uid, center.x() / CANVAS_WIDTH, center.y() / CANVAS_HEIGHT);
}

QString PluginGraphEditor::nodeTitle(const proto::Node& node) const
{
	if (!node.has_plugin())
		return QStringLiteral("node");

	auto title = QString::fromStdString(node.plugin().name());

	if (!node.plugin().format_name().empty())
		title += QStringLiteral(" (") + QString::fromStdString(node.plugin().format_name()) + ')';

	return title;
}

QString PluginGraphEditor::portLabel(const proto::ProcessorInfo& info, bool isInput, int portIndex) const
{
	const auto& buses = isInput ? info.input_buses() : info.output_buses();

	int busStartIndex = 0;
	for (int busIndex = 0; busIndex < buses.size(); ++busIndex)
	{
		const auto& bus = buses[busIndex];
		if (portIndex < busStartIndex + bus.channels().size())
		{
			const int indexInBus = portIndex - busStartIndex;
			QString name = indexInBus < bus.channels().size()
			                   ? QString::fromStdString(bus.channels(indexInBus))
			                   : QString::number(indexInBus + 1);
			if (busIndex > 0)
			{
				const QString prefix =
				    buses.size() > 2 ? QString("AUX%1 ").arg(busIndex) : QStringLiteral("AUX ");
				return prefix + name;
			}
			return name;
		}
		busStartIndex += bus.channels().size();
	}

	return QString::number(portIndex + 1);
}

bool PluginGraphEditor::validateConnection(const proto::Connection& viewConnection) const
{
	const auto& model = _client.pluginGraphMirror().model();

	if (_client.pluginGraphMirror().isConnected(toEngineConnection(viewConnection)))
		return false;

	bool sourceValid = false;
	bool destinationValid = false;

	const auto sourceChannel = viewConnection.source_channel();
	const auto destinationChannel = viewConnection.destination_channel();

	if (viewConnection.source_node() == GLOBAL_INPUT_UID)
	{
		sourceValid = sourceChannel >= 0 && sourceChannel < (int)model.inputs().size();
	}
	else if (const auto* source = _client.pluginGraphMirror().findNode(viewConnection.source_node()))
	{
		const auto& info = source->processor();
		sourceValid = sourceChannel == MIDI_CHANNEL
		                  ? info.produces_midi()
		                  : (sourceChannel >= 0 && sourceChannel < info.num_outs());
	}

	if (viewConnection.destination_node() == GLOBAL_OUTPUT_UID)
	{
		destinationValid =
		    destinationChannel >= 0 && destinationChannel < (int)model.outputs().size();
	}
	else if (const auto* destination =
	             _client.pluginGraphMirror().findNode(viewConnection.destination_node()))
	{
		const auto& info = destination->processor();
		destinationValid = destinationChannel == MIDI_CHANNEL
		                       ? info.accepts_midi()
		                       : (destinationChannel >= 0 && destinationChannel < info.num_ins());
	}

	return sourceValid && destinationValid;
}

int PluginGraphEditor::channelForPort(std::uint32_t viewUid, bool isInput, int portIndex) const
{
	if (viewUid == GLOBAL_INPUT_UID || viewUid == GLOBAL_OUTPUT_UID)
		return portIndex;

	if (const auto* node = _client.pluginGraphMirror().findNode(viewUid))
	{
		const auto& info = node->processor();
		if (isInput)
		{
			if (portIndex == info.num_ins() && info.accepts_midi())
				return MIDI_CHANNEL;
		}
		else if (portIndex == info.num_outs() && info.produces_midi())
		{
			return MIDI_CHANNEL;
		}
	}

	return portIndex;
}

int PluginGraphEditor::portIndexForChannel(std::uint32_t viewUid, bool isInput, int channel) const
{
	if (channel != MIDI_CHANNEL)
		return channel;

	if (const auto* node = _client.pluginGraphMirror().findNode(viewUid))
		return isInput ? node->processor().num_ins() : node->processor().num_outs();

	return channel;
}

std::uint32_t PluginGraphEditor::toViewNodeUid(std::uint32_t engineUid) const
{
	const auto& model = _client.pluginGraphMirror().model();

	if (engineUid == model.global_input_node())
		return GLOBAL_INPUT_UID;
	if (engineUid == model.global_output_node())
		return GLOBAL_OUTPUT_UID;

	return engineUid;
}

std::uint32_t PluginGraphEditor::toEngineNodeUid(std::uint32_t viewUid) const
{
	const auto& model = _client.pluginGraphMirror().model();

	if (viewUid == GLOBAL_INPUT_UID)
		return model.global_input_node();
	if (viewUid == GLOBAL_OUTPUT_UID)
		return model.global_output_node();

	return viewUid;
}

proto::Connection PluginGraphEditor::toEngineConnection(const proto::Connection& viewConnection) const
{
	proto::Connection connection = viewConnection;
	connection.set_source_node(toEngineNodeUid(viewConnection.source_node()));
	connection.set_destination_node(toEngineNodeUid(viewConnection.destination_node()));
	return connection;
}

bool PluginGraphEditor::connectionEquals(const proto::Connection& a, const proto::Connection& b)
{
	return a.source_node() == b.source_node() && a.source_channel() == b.source_channel() &&
	       a.destination_node() == b.destination_node() &&
	       a.destination_channel() == b.destination_channel();
}

bool PluginGraphEditor::findConnection(const QList<proto::Connection>& list,
                                 const proto::Connection& connection)
{
	return std::any_of(list.begin(), list.end(),
	                   [&connection](const auto& c) { return connectionEquals(c, connection); });
}
