#include "JackGraphEditor.h"

#include <QNodeFlow/NodeItem.h>
#include <QNodeFlow/NodeView.h>
#include <QNodeFlow/PortItem.h>

#include <QMenu>
#include <QMessageBox>
#include <QVBoxLayout>

#include <algorithm>

using QNodeFlow::NodeItem;
using QNodeFlow::NodeView;

namespace {
constexpr double CANVAS_WIDTH = 1920.0;
constexpr double CANVAS_HEIGHT = 1080.0;
} // namespace

JackGraphEditor::JackGraphEditor(EngineClient& c, QWidget* parent)
    : QWidget(parent), _client(c), _view(NodeView::create<QString>(this))
{
	auto* layout = new QVBoxLayout(this);
	layout->setContentsMargins(0, 0, 0, 0);
	layout->addWidget(_view);

	_view->setCanvasSize(CANVAS_WIDTH, CANVAS_HEIGHT);

	// clang-format off
	connect(_view, &NodeView::nodeAdded, this, &JackGraphEditor::onNodeAdded);
	connect(_view, &NodeView::nodeRemoved, this, &JackGraphEditor::onNodeRemoved);

	connect(_view, &NodeView::connectionAdded, this, &JackGraphEditor::onConnectionAdded);
	connect(_view, &NodeView::connectionRemoved, this, &JackGraphEditor::onConnectionRemoved);

	connect(_view, &NodeView::nodeContextMenuRequested, this,
	        &JackGraphEditor::onNodeContextMenuRequested);

	connect(&_client.jackGraphMirror(), &JackGraphMirror::changed, this, &JackGraphEditor::syncWithMirror);
	// clang-format on

	syncWithMirror();
}

void JackGraphEditor::onNodeAdded(const QVariant& id)
{
	_viewNodes.append(id.toString());
}

void JackGraphEditor::onNodeRemoved(const QVariant& id)
{
	_viewNodes.removeOne(id.toString());

	// JACK clients cannot be deleted from here; a Delete key press removes
	// the node only from the view, so restore it from the mirror right away
	// (unless the removal came from a sync, where the client is really gone).
	if (!_syncing)
		syncWithMirror();
}

void JackGraphEditor::onConnectionAdded(const QVariant& sourceId,
                                        int sourcePort,
                                        const QVariant& destinationId,
                                        int destinationPort)
{
	const auto source = portFullName(sourceId.toString(), false, sourcePort);
	const auto destination = portFullName(destinationId.toString(), true, destinationPort);

	if (source.isEmpty() || destination.isEmpty())
		return;

	proto::JackConnection connection;
	connection.set_source(source.toStdString());
	connection.set_destination(destination.toStdString());

	if (_syncing)
	{
		_viewConnections.append(connection);
		return;
	}

	if (!validateConnection(connection))
	{
		_view->removeConnection(sourceId, sourcePort, destinationId, destinationPort);
		QMessageBox::warning(this, tr("Connection refused"), tr("These ports cannot be connected."));
		return;
	}

	_viewConnections.append(connection);
	_client.connectJackPorts(source, destination);
}

void JackGraphEditor::onConnectionRemoved(const QVariant& sourceId,
                                          int sourcePort,
                                          const QVariant& destinationId,
                                          int destinationPort)
{
	const auto source = portFullName(sourceId.toString(), false, sourcePort);
	const auto destination = portFullName(destinationId.toString(), true, destinationPort);

	if (source.isEmpty() || destination.isEmpty())
		return;

	proto::JackConnection connection;
	connection.set_source(source.toStdString());
	connection.set_destination(destination.toStdString());

	const auto iter = std::find_if(
	    _viewConnections.begin(), _viewConnections.end(),
	    [&connection](const auto& c)
	    { return c.source() == connection.source() && c.destination() == connection.destination(); });
	if (iter != _viewConnections.end())
		_viewConnections.erase(iter);

	if (!_syncing)
		_client.disconnectJackPorts(source, destination);
}

void JackGraphEditor::onNodeContextMenuRequested(const QVariant& id, const QPoint& globalPosition)
{
	const auto clientName = id.toString();
	QMenu menu(this);
	menu.addAction(tr("Disconnect all ports"), [this, clientName] { disconnectAllPorts(clientName); });
	menu.exec(globalPosition);
}

void JackGraphEditor::syncWithMirror()
{
	_syncing = true;
	syncNodes();
	syncConnections();
	_syncing = false;
}

void JackGraphEditor::syncNodes()
{
	// Drop nodes that are gone from the mirror.
	for (int i = _viewNodes.size() - 1; i >= 0; --i)
		if (_client.jackGraphMirror().findClient(_viewNodes[i]) == nullptr)
			_view->removeNode(_viewNodes[i]);

	int index = 0;
	for (const auto& client : _client.jackGraphMirror().model().clients())
	{
		const auto name = QString::fromStdString(client.name());
		auto* item = _view->findNode(name);

		const auto portsDiffer = [&]
		{
			if (item == nullptr)
				return true;
			if (item->inputsCount() != (int)client.inputs().size() ||
			    item->outputsCount() != (int)client.outputs().size())
				return true;
			for (int i = 0; i < (int)client.inputs().size(); ++i)
				if (item->inputPort(i)->name() != QString::fromStdString(client.inputs()[i].short_name()))
					return true;
			for (int i = 0; i < (int)client.outputs().size(); ++i)
				if (item->outputPort(i)->name() != QString::fromStdString(client.outputs()[i].short_name()))
					return true;
			return false;
		};

		if (portsDiffer())
		{
			if (item != nullptr)
				_view->removeNode(name);

			item = _view->addNode(name, name);
			for (const auto& port : client.inputs())
				item->addInputPort(QString::fromStdString(port.short_name()));
			for (const auto& port : client.outputs())
				item->addOutputPort(QString::fromStdString(port.short_name()));

			connect(item, &NodeItem::positionChanged, this,
			        [this, name] { onNodePositionChanged(name); });
		}

		// First appearance: a deterministic grid slot, remembered locally so
		// later snapshots keep the dragged position.
		if (!_positions.contains(name))
			_positions[name] =
			    QPointF(0.18 + (index % 4) * 0.22, 0.18 + (index / 4) * 0.28);

		const auto position = _positions[name];
		item->setPos(position.x() * CANVAS_WIDTH - item->width() / 2,
		             position.y() * CANVAS_HEIGHT - item->height() / 2);

		++index;
	}
}

void JackGraphEditor::syncConnections()
{
	// Drop view connections that are gone from the mirror. Removing one
	// from the view emits connectionRemoved, whose handler (while _syncing)
	// already takes it out of _viewConnections.
	for (int i = _viewConnections.size() - 1; i >= 0; --i)
	{
		const auto connection = _viewConnections[i];

		if (!_client.jackGraphMirror().isConnected(
		        QString::fromStdString(connection.source()),
		        QString::fromStdString(connection.destination())))
		{
			const auto source = QString::fromStdString(connection.source());
			const auto destination = QString::fromStdString(connection.destination());
			const auto sourceIndex = portIndexForFullName(source, false);
			const auto destinationIndex = portIndexForFullName(destination, true);

			const auto* sourcePort = _client.jackGraphMirror().findPort(source);
			const auto* destinationPort = _client.jackGraphMirror().findPort(destination);

			if (sourcePort != nullptr && destinationPort != nullptr && sourceIndex >= 0 &&
			    destinationIndex >= 0)
				_view->removeConnection(
				    QString::fromStdString(sourcePort->client_name()), sourceIndex,
				    QString::fromStdString(destinationPort->client_name()), destinationIndex);
		}
	}

	for (const auto& connection : _client.jackGraphMirror().model().connections())
	{
		const auto source = QString::fromStdString(connection.source());
		const auto destination = QString::fromStdString(connection.destination());

		const auto* sourcePort = _client.jackGraphMirror().findPort(source);
		const auto* destinationPort = _client.jackGraphMirror().findPort(destination);
		if (sourcePort == nullptr || destinationPort == nullptr)
			continue;

		const auto sourceIndex = portIndexForFullName(source, false);
		const auto destinationIndex = portIndexForFullName(destination, true);
		if (sourceIndex < 0 || destinationIndex < 0)
			continue;

		if (std::any_of(_viewConnections.begin(), _viewConnections.end(),
		                [&connection](const auto& c)
		                { return c.source() == connection.source() &&
		                       c.destination() == connection.destination(); }))
			continue;

		_view->addConnection(QString::fromStdString(sourcePort->client_name()), sourceIndex,
		                    QString::fromStdString(destinationPort->client_name()), destinationIndex);
	}
}

void JackGraphEditor::onNodePositionChanged(const QString& clientName)
{
	if (_syncing)
		return;

	const auto* node = _view->findNode(clientName);
	if (node == nullptr)
		return;

	const auto center = node->pos() + QPointF(node->width() / 2, node->height() / 2);
	_positions[clientName] = QPointF(center.x() / CANVAS_WIDTH, center.y() / CANVAS_HEIGHT);
}

void JackGraphEditor::disconnectAllPorts(const QString& clientName)
{
	for (const auto& connection : _client.jackGraphMirror().model().connections())
	{
		const auto* source = _client.jackGraphMirror().findPort(QString::fromStdString(connection.source()));
		const auto* destination =
		    _client.jackGraphMirror().findPort(QString::fromStdString(connection.destination()));

		if ((source != nullptr && QString::fromStdString(source->client_name()) == clientName) ||
		    (destination != nullptr && QString::fromStdString(destination->client_name()) == clientName))
			_client.disconnectJackPorts(QString::fromStdString(connection.source()),
			                           QString::fromStdString(connection.destination()));
	}
}

bool JackGraphEditor::validateConnection(const proto::JackConnection& connection) const
{
	const auto* source = _client.jackGraphMirror().findPort(QString::fromStdString(connection.source()));
	const auto* destination = _client.jackGraphMirror().findPort(QString::fromStdString(connection.destination()));

	if (source == nullptr || destination == nullptr)
		return false;

	// JACK requires an output -> input connection of identical port types.
	if (!source->is_input() && destination->is_input() && source->type() == destination->type() &&
	    source->full_name() != destination->full_name() &&
	    !_client.jackGraphMirror().isConnected(
	        QString::fromStdString(connection.source()),
	        QString::fromStdString(connection.destination())))
		return true;

	return false;
}

QString JackGraphEditor::portFullName(const QString& clientName, bool isInput, int portIndex) const
{
	const auto* port = _client.jackGraphMirror().portAt(clientName, isInput, portIndex);
	return port != nullptr ? QString::fromStdString(port->full_name()) : QString{};
}

int JackGraphEditor::portIndexForFullName(const QString& fullName, bool isInput) const
{
	const auto* port = _client.jackGraphMirror().findPort(fullName);
	if (port == nullptr)
		return -1;

	const auto* client = _client.jackGraphMirror().findClient(QString::fromStdString(port->client_name()));
	if (client == nullptr)
		return -1;

	const auto& ports = isInput ? client->inputs() : client->outputs();
	for (int i = 0; i < (int)ports.size(); ++i)
		if (QString::fromStdString(ports[i].full_name()) == fullName)
			return i;

	return -1;
}
