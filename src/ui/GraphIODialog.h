#pragma once

#include "EngineClient.h"

#include <QDialog>

class QComboBox;
class QLineEdit;
class QListWidget;
class QPushButton;

/**
 * A modal dialog for adding, removing and editing the input and output
 * endpoints of a graph.
 */
class GraphIODialog final : public QDialog
{
	Q_OBJECT
public:
	explicit GraphIODialog(EngineClient& client);

private:
	void rowSelected(bool isInput, int index);
	void updateEditingControls();
	void addEndpoint(bool isInput);
	void removeSelected();
	void refreshLists();

	const ::google::protobuf::RepeatedPtrField<proto::IOEndpoint>& endpoints(bool isInput) const
	{
		return isInput ? client.graphMirror().model().inputs()
		               : client.graphMirror().model().outputs();
	}

	EngineClient& client;
	QListWidget* inputList;
	QListWidget* outputList;
	QLineEdit* nameEditor;
	QComboBox* channelsCombo;
	QPushButton* removeButton;

	bool currentIsInput = true;
	int currentIndex = -1;
	bool updatingUI = false;

	// Select this list's last row on the next refresh (a new endpoint).
	bool pendingSelectInput = false;
	bool pendingSelectOutput = false;

	GraphIODialog(const GraphIODialog&) = delete;
	GraphIODialog& operator=(const GraphIODialog&) = delete;
};
