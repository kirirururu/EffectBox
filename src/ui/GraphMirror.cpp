#include "GraphMirror.h"

void GraphMirror::applySnapshot(proto::GraphSnapshot snapshot)
{
	_data = std::move(snapshot);
	emit changed();
}

void GraphMirror::setNodePositionLocal(std::uint32_t uid, double x, double y)
{
	for (auto& node : *_data.mutable_nodes())
		if (node.uid() == uid)
		{
			node.set_x(x);
			node.set_y(y);
			return;
		}
}

const proto::GraphSnapshot& GraphMirror::model() const
{
	return _data;
}

bool GraphMirror::isDirty() const
{
	return _data.dirty();
}

const proto::Node* GraphMirror::findNode(std::uint32_t uid) const
{
	for (const auto& node : _data.nodes())
		if (node.uid() == uid)
			return &node;

	return nullptr;
}

bool GraphMirror::isConnected(const proto::Connection& connection) const
{
	for (const auto& c : _data.connections())
	{
		if (c.source_node() == connection.source_node() &&
		    c.source_channel() == connection.source_channel() &&
		    c.destination_node() == connection.destination_node() &&
		    c.destination_channel() == connection.destination_channel())
			return true;
	}

	return false;
}
