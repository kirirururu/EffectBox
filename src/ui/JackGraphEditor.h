#pragma once

#include "EngineClient.h"

#include <QList>
#include <QMap>
#include <QPointF>
#include <QString>
#include <QWidget>

namespace QNodeFlow {
class NodeView;
}

/**
 * A widget that displays and edits the JACK server graph (clients, ports
 * and connections) on QNodeFlow, working on a local mirror synced with the
 * engine process.
 *
 * Unlike the plug-in graph editor there are no global input/output nodes:
 * every JACK client is a regular node with its own input and output ports,
 * identified by its client name. Node positions are local to this widget
 * only (the engine and the JACK server have no notion of them), so dragging
 * a node sends no RPC.
 */
class JackGraphEditor final : public QWidget
{
	Q_OBJECT
public:
	explicit JackGraphEditor(EngineClient& client, QWidget* parent = nullptr);

private slots:
	void onNodeAdded(const QVariant& id);
	void onNodeRemoved(const QVariant& id);

	void onConnectionAdded(const QVariant& sourceId,
	                       int sourcePort,
	                       const QVariant& destinationId,
	                       int destinationPort);
	void onConnectionRemoved(const QVariant& sourceId,
	                         int sourcePort,
	                         const QVariant& destinationId,
	                         int destinationPort);

	void onNodeContextMenuRequested(const QVariant& id, const QPoint& globalPosition);

private:
	void syncWithMirror();
	void syncNodes();
	void syncConnections();

	void onNodePositionChanged(const QString& clientName);
	void disconnectAllPorts(const QString& clientName);

	bool validateConnection(const proto::JackConnection& connection) const;

	/** The full port name ("client:port") for a view port, or {} if the
	    port no longer exists in the mirror. */
	QString portFullName(const QString& clientName, bool isInput, int portIndex) const;

	/** The port index of a full port name within its client's port list,
	    or -1 if the port is gone. */
	int portIndexForFullName(const QString& fullName, bool isInput) const;

	EngineClient& _client;
	QNodeFlow::NodeView* _view;

	// Clients currently present in the view (client names).
	QList<QString> _viewNodes;
	QList<proto::JackConnection> _viewConnections;

	// Node positions in canvas-relative coordinates (0..1), local only.
	QMap<QString, QPointF> _positions;

	// True while resynchronizing from the mirror; suppresses RPCs for view
	// changes made by the sync itself.
	bool _syncing = false;
};
