#pragma once

#include "EngineClient.h"

#include <QDialog>
#include <QSettings>

class QListWidget;

/** A non-modal window listing the plug-ins available in the engine. */
class PluginListDialog final : public QDialog
{
	Q_OBJECT
public:
	explicit PluginListDialog(EngineClient& client, QWidget* parent = nullptr);

private:
	void refresh();
	void closeEvent(QCloseEvent* event) override;

	EngineClient& client;
	QListWidget* list;
	QSettings settings{"EffectBox", "EffectBox UI"};

	PluginListDialog(const PluginListDialog&) = delete;
	PluginListDialog& operator=(const PluginListDialog&) = delete;
};
