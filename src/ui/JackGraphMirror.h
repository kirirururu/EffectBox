#pragma once

#include "EffectBoxTypes.pb.h"

#include <QObject>
#include <QString>

/**
 * Local mirror of the JACK server graph (clients, ports and connections).
 *
 * Updated by JackGraphChanged events and by the initial snapshot fetch;
 * emits changed() after each snapshot so the editor can resynchronise.
 * Lives on the GUI thread. Node positions are not part of this mirror:
 * they are kept locally by the editor only.
 */
class JackGraphMirror final : public QObject
{
	Q_OBJECT
public:
	void applySnapshot(proto::JackGraphSnapshot snapshot);

	const proto::JackGraphSnapshot& model() const;

	const proto::JackClient* findClient(const QString& name) const;

	/** The port of a client by direction and index (server order). */
	const proto::JackPort* portAt(const QString& clientName, bool isInput, int index) const;

	/** The port by its full name ("client:port"). */
	const proto::JackPort* findPort(const QString& fullName) const;

	bool isConnected(const QString& source, const QString& destination) const;

signals:
	void changed();

private:
	proto::JackGraphSnapshot _data;
};
