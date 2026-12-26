#pragma once

#include "EffectBoxTypes.pb.h"

#include <QObject>

/**
 * Local mirror of the engine's graph topology.
 *
 * Updated by snapshot events and by local edits (node dragging) that are sent
 * to the engine; emits changed() after each snapshot so the editor can
 * resynchronize. Lives on the GUI thread.
 */
class PluginGraphMirror final : public QObject
{
	Q_OBJECT
public:
	void applySnapshot(proto::GraphSnapshot snapshot);

	/** Updates a node position locally without notifying listeners. */
	void setNodePositionLocal(std::uint32_t uid, double x, double y);

	const proto::GraphSnapshot& model() const;

	/** True if the engine's graph has unsaved changes. */
	bool isDirty() const;

	const proto::Node* findNode(std::uint32_t uid) const;
	bool isConnected(const proto::Connection& connection) const;

signals:
	void changed();

private:
	proto::GraphSnapshot _data;
};
