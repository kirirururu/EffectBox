#pragma once

#include "EngineClient.h"

#include <QMainWindow>
#include <QSettings>

#include <functional>

class QAction;
class QMenu;
class GraphEditor;
class PluginListDialog;

/**
 * The main application window: the graph editor, the menu bar, and the file
 * operations (new / open / save / save as) on the engine's graph.
 */
class MainWindow final : public QMainWindow
{
	Q_OBJECT
public:
	/** @param fileToOpen a graph file passed on the command line; it is opened
	    once the engine is connected. */
	explicit MainWindow(EngineClient& client, QString fileToOpen = {});

	/** Runs once after the client has fetched the initial engine state. */
	void handleEngineConnected();

	/** Loads a graph file into the engine, prompting to save changes if needed. */
	void openGraphFile(const QString& path);

protected:
	void closeEvent(QCloseEvent* event) override;

private:
	void buildMenus();
	void updatePluginMenu();
	void updateRecentFilesMenu();
	void refreshPluginListWindow();

	void promptSaveChanges(std::function<void()> proceed);
	void saveToCurrentFile(std::function<void()> onDone);
	void saveGraphAs(std::function<void()> onDone);
	void addRecentFile(const QString& path);
	void showGraphIOEditor();

	void updateTitle();

	QString currentGraphFile() const;

	bool graphIsDirty() const;

	EngineClient& client;
	GraphEditor* editor;

	QMenu* pluginMenu = nullptr;
	QMenu* recentFilesMenu = nullptr;
	QAction* doublePrecisionAction = nullptr;
	QAction* autoScaleAction = nullptr;

	PluginListDialog* pluginListWindow = nullptr;

	bool doublePrecisionEnabled = false;
	bool autoScaleEnabled = false;

	QSettings settings{"EffectBox", "EffectBox UI"};
};
