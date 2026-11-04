#include "GraphIODialog.h"

#include <QComboBox>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QVBoxLayout>

//==============================================================================
GraphIODialog::GraphIODialog(EngineClient& c) : client(c)
{
	setWindowTitle(tr("Graph Inputs/Outputs"));

	inputList = new QListWidget(this);
	outputList = new QListWidget(this);
	nameEditor = new QLineEdit(this);
	channelsCombo = new QComboBox(this);
	channelsCombo->addItem(tr("Mono"), 1);
	channelsCombo->addItem(tr("Stereo"), 2);
	removeButton = new QPushButton(tr("Remove"), this);
	removeButton->setEnabled(false);

	auto* addInputButton = new QPushButton(tr("Add Input"), this);
	auto* addOutputButton = new QPushButton(tr("Add Output"), this);

	auto* topRow = new QHBoxLayout;
	topRow->addWidget(addInputButton);
	topRow->addStretch(1);
	topRow->addWidget(addOutputButton);

	auto* grid = new QGridLayout;
	grid->addWidget(new QLabel(tr("Inputs"), this), 0, 0);
	grid->addWidget(new QLabel(tr("Outputs"), this), 0, 1);
	grid->addWidget(inputList, 1, 0);
	grid->addWidget(outputList, 1, 1);

	auto* bottomRow = new QGridLayout;
	bottomRow->addWidget(new QLabel(tr("Name"), this), 0, 0);
	bottomRow->addWidget(nameEditor, 0, 1);
	bottomRow->addWidget(new QLabel(tr("Channels"), this), 0, 2);
	bottomRow->addWidget(channelsCombo, 0, 3);
	bottomRow->addWidget(removeButton, 0, 4);

	auto* root = new QVBoxLayout(this);
	root->addLayout(topRow);
	root->addLayout(grid, 1);
	root->addLayout(bottomRow);

	connect(&client.graphMirror(), &GraphMirror::changed, this, &GraphIODialog::refreshLists);

	connect(inputList, &QListWidget::currentRowChanged, this,
	        [this](int row) { rowSelected(true, row); });
	connect(outputList, &QListWidget::currentRowChanged, this,
	        [this](int row) { rowSelected(false, row); });

	connect(nameEditor, &QLineEdit::textEdited, this,
	        [this](const QString& text)
	        {
		        if (updatingUI)
			        return;

		        const auto& eps = endpoints(currentIsInput);
		        if (currentIndex < 0 || currentIndex >= (int)eps.size())
			        return;

		        client.setIOEndpointName(QString::fromStdString(eps[currentIndex].id()), text,
		                                 currentIsInput);
	        });

	connect(channelsCombo, &QComboBox::currentIndexChanged, this,
	        [this]
	        {
		        if (updatingUI)
			        return;

		        const auto& eps = endpoints(currentIsInput);
		        if (currentIndex < 0 || currentIndex >= (int)eps.size())
			        return;

		        client.setIOEndpointChannels(QString::fromStdString(eps[currentIndex].id()),
		                                     channelsCombo->currentData().toInt(), currentIsInput);
	        });

	connect(addInputButton, &QPushButton::clicked, this, [this] { addEndpoint(true); });
	connect(addOutputButton, &QPushButton::clicked, this, [this] { addEndpoint(false); });
	connect(removeButton, &QPushButton::clicked, this, [this] { removeSelected(); });

	refreshLists();

	if (!endpoints(true).empty())
		inputList->setCurrentRow(0);
}

//==============================================================================
void GraphIODialog::rowSelected(bool isInput, int index)
{
	currentIsInput = isInput;
	currentIndex = index;
	removeButton->setEnabled(index >= 0);
	updateEditingControls();
}

void GraphIODialog::updateEditingControls()
{
	const auto& eps = endpoints(currentIsInput);

	updatingUI = true;

	if (currentIndex < 0 || currentIndex >= (int)eps.size())
	{
		nameEditor->clear();
		channelsCombo->setCurrentIndex(-1);
	}
	else
	{
		const auto& endpoint = eps[currentIndex];
		nameEditor->setText(QString::fromStdString(endpoint.name()));
		channelsCombo->setCurrentIndex(endpoint.num_channels() == 2 ? 1 : 0);
	}

	updatingUI = false;
}

void GraphIODialog::addEndpoint(bool isInput)
{
	const auto count = (int)endpoints(isInput).size();
	const auto name = (isInput ? tr("Input ") : tr("Output ")) + QString::number(count + 1);

	client.addIOEndpoint(name, 1, isInput);

	// Select the new (last) endpoint when the engine's snapshot arrives.
	if (isInput)
		pendingSelectInput = true;
	else
		pendingSelectOutput = true;
}

void GraphIODialog::removeSelected()
{
	const auto& eps = endpoints(currentIsInput);
	if (currentIndex < 0 || currentIndex >= (int)eps.size())
		return;

	client.removeIOEndpoint(QString::fromStdString(eps[currentIndex].id()), currentIsInput);
}

void GraphIODialog::refreshLists()
{
	const auto refreshList = [this](QListWidget* list, bool isInput)
	{
		const auto& eps = endpoints(isInput);

		QString selectedId;
		if (isInput == currentIsInput && currentIndex >= 0 && currentIndex < (int)eps.size())
			selectedId = QString::fromStdString(eps[currentIndex].id());

		const bool selectLast = isInput ? pendingSelectInput : pendingSelectOutput;
		pendingSelectInput = false;
		pendingSelectOutput = false;

		list->blockSignals(true);
		list->clear();

		for (const auto& endpoint : eps)
		{
			const auto id = QString::fromStdString(endpoint.id());

			auto* item = new QListWidgetItem(
			    QString::fromStdString(endpoint.name()) + "   (" +
			    (endpoint.num_channels() == 2 ? tr("Stereo") : tr("Mono")) + ")");
			item->setData(Qt::UserRole, id);
			list->addItem(item);

			if (id == selectedId)
				list->setCurrentRow(list->count() - 1);
		}

		if (selectLast && list->count() > 0)
			list->setCurrentRow(list->count() - 1);

		list->blockSignals(false);
	};

	refreshList(inputList, true);
	refreshList(outputList, false);

	// Keep the selection state consistent after a list shrank.
	const auto& eps = endpoints(currentIsInput);
	if (currentIndex >= (int)eps.size())
		currentIndex = (int)eps.size() - 1;

	rowSelected(currentIsInput, currentIndex);
}
