#include "JackGraphMirror.h"

void JackGraphMirror::applySnapshot(proto::JackGraphSnapshot snapshot)
{
	_data = std::move(snapshot);
	emit changed();
}

const proto::JackGraphSnapshot& JackGraphMirror::model() const
{
	return _data;
}

const proto::JackClient* JackGraphMirror::findClient(const QString& name) const
{
	for (const auto& client : _data.clients())
		if (QString::fromStdString(client.name()) == name)
			return &client;

	return nullptr;
}

const proto::JackPort* JackGraphMirror::portAt(const QString& clientName, bool isInput, int index) const
{
	const auto* client = findClient(clientName);
	if (client == nullptr)
		return nullptr;

	const auto& ports = isInput ? client->inputs() : client->outputs();
	if (index < 0 || index >= (int)ports.size())
		return nullptr;

	return &ports.Get(index);
}

const proto::JackPort* JackGraphMirror::findPort(const QString& fullName) const
{
	// Index into the mirror's own fields directly: iterating an
	// initializer_list of {inputs(), outputs()} would copy the
	// RepeatedPtrFields (deep copies), and a pointer into such a copy
	// dangles once findPort returns.
	for (const auto& client : _data.clients())
	{
		for (int i = 0; i < client.inputs().size(); ++i)
			if (QString::fromStdString(client.inputs()[i].full_name()) == fullName)
				return &client.inputs()[i];

		for (int i = 0; i < client.outputs().size(); ++i)
			if (QString::fromStdString(client.outputs()[i].full_name()) == fullName)
				return &client.outputs()[i];
	}

	return nullptr;
}

bool JackGraphMirror::isConnected(const QString& source, const QString& destination) const
{
	for (const auto& connection : _data.connections())
		if (QString::fromStdString(connection.source()) == source &&
		    QString::fromStdString(connection.destination()) == destination)
			return true;

	return false;
}
