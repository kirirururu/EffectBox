#pragma once

#include "EngineClient.h"

#include <QList>
#include <QPoint>
#include <QPointF>
#include <QWidget>

namespace QNodeFlow {
class NodeView;
}

/**
 * A widget that displays and edits the graph topology on QNodeFlow, working
 * on a local mirror synced with the engine process.
 *
 * The mirror stores node positions relative to a fixed-size canvas (0..1);
 * this widget maps them to and from scene coordinates.
 */
class PluginGraphEditor final : public QWidget
{
	Q_OBJECT
public:
	explicit PluginGraphEditor(EngineClient& client, QWidget* parent = nullptr);

	/** Creates a plugin at the given scene position. */
	void createPlugin(const proto::PluginDescription& plugin, const QPointF& scenePosition);

	/** A random point near the center of the visible area, for plugin creation. */
	QPointF randomVisibleScenePosition() const;

	bool eventFilter(QObject* watched, QEvent* event) override;

signals:
	void graphFileDropped(const QString& path);

protected:
	void dragEnterEvent(QDragEnterEvent* event) override;
	void dropEvent(QDropEvent* event) override;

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

	void onNodeDoubleClicked(const QVariant& id);
	void onNodeContextMenuRequested(const QVariant& id, const QPoint& globalPosition);

private:
	void syncWithMirror();
	void syncNodes();
	void syncGlobalEndpoints();
	void syncConnections();

	void nodePositionChanged(std::uint32_t uid);
	void finishNodeDrag();

	QString nodeTitle(const proto::Node& node) const;
	QString portLabel(const proto::ProcessorInfo& info, bool isInput, int portIndex) const;

	bool validateConnection(const proto::Connection& viewConnection) const;

	int channelForPort(std::uint32_t viewUid, bool isInput, int portIndex) const;
	int portIndexForChannel(std::uint32_t viewUid, bool isInput, int channel) const;

	// The engine's global I/O nodes are regular graph nodes with their own
	// uids (reported in the snapshot); the view uses fixed ids for them.
	std::uint32_t toViewNodeUid(std::uint32_t engineUid) const;
	std::uint32_t toEngineNodeUid(std::uint32_t viewUid) const;

	proto::Connection toEngineConnection(const proto::Connection& viewConnection) const;

	static bool connectionEquals(const proto::Connection& a, const proto::Connection& b);

	static bool findConnection(const QList<proto::Connection>& list,
	                           const proto::Connection& connection);

	EngineClient& _client;
	QNodeFlow::NodeView* _view;

	// Items currently present in the view (view uid space).
	QList<std::uint32_t> _viewNodes;
	QList<proto::Connection> _viewConnections;

	// True while resynchronizing from the mirror; suppresses RPCs for view
	// changes made by the sync itself.
	bool _syncing = false;

	// The node currently being dragged; its position is sent to the engine on
	// mouse release.
	std::uint32_t _draggingUid = 0;
};
