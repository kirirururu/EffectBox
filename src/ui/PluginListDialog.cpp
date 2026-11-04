#include "PluginListDialog.h"

#include <QCloseEvent>
#include <QListWidget>
#include <QVBoxLayout>

PluginListDialog::PluginListDialog(EngineClient& c, QWidget* parent)
    : client(c), list(new QListWidget(this))
{
	setWindowTitle(tr("Available Plugins"));
	setAttribute(Qt::WA_DeleteOnClose);

	auto* layout = new QVBoxLayout(this);
	layout->addWidget(list);

	resize(360, 480);
	restoreGeometry(settings.value("listWindowPos").toByteArray());

	connect(&client, &EngineClient::pluginListChanged, this, &PluginListDialog::refresh);
	refresh();
}

void PluginListDialog::refresh()
{
	const int currentRow = list->currentRow();

	list->clear();

	for (const auto& plugin : client.plugins())
	{
		auto name = QString::fromStdString(plugin.name());
		if (!plugin.manufacturer().empty())
			name += QStringLiteral("  (") + QString::fromStdString(plugin.manufacturer()) + ')';

		list->addItem(name);
	}

	if (currentRow >= 0 && currentRow < list->count())
		list->setCurrentRow(currentRow);
}

void PluginListDialog::closeEvent(QCloseEvent* event)
{
	settings.setValue("listWindowPos", saveGeometry());
	QDialog::closeEvent(event);
}
