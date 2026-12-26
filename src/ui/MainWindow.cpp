#include "MainWindow.h"

#include "GraphIODialog.h"
#include "JackGraphEditor.h"
#include "ModeSwitch.h"
#include "PluginGraphEditor.h"
#include "PluginListDialog.h"

#include <QApplication>
#include <QCloseEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QStackedWidget>
#include <QVBoxLayout>

//==============================================================================
MainWindow::MainWindow(EngineClient& c, QString fileToOpen)
    : client(c),
      stack(new QStackedWidget(this)),
      pluginGraphEditor(new PluginGraphEditor(client, this)),
      jackGraphEditor(new JackGraphEditor(client, this))
{
	// The plugin graph editor lives on "Processing"; the JACK routing editor - on "Routing".
	stack->addWidget(pluginGraphEditor);
	stack->addWidget(jackGraphEditor);

	auto* central = new QWidget(this);
	auto* layout = new QVBoxLayout(central);
	layout->setContentsMargins(0, 0, 0, 0);

	modeSwitch = new ModeSwitch(tr("Processing"), tr("Routing"), central);

	auto* switchRow = new QHBoxLayout();
	switchRow->setContentsMargins(0, 8, 0, 1);
	switchRow->addStretch(1);
	switchRow->addWidget(modeSwitch);
	switchRow->addStretch(1);
	layout->addLayout(switchRow);
	layout->addWidget(stack);

	setCentralWidget(central);

	connect(modeSwitch, &ModeSwitch::indexChanged, this,
	        [this](int index) { stack->setCurrentIndex(index); });
	setAcceptDrops(true);
	buildMenus();

	connect(&client, &EngineClient::engineConnected, this,
	        [this, fileToOpen = std::move(fileToOpen)]
	        {
		        handleEngineConnected();

		        if (!fileToOpen.isEmpty() && QFileInfo(fileToOpen).isFile())
			        openGraphFile(fileToOpen);
	        });

	connect(&client, &EngineClient::pluginListChanged, this,
	        [this]
	        {
		        updatePluginMenu();
		        refreshPluginListWindow();
	        });

	connect(&client, &EngineClient::pluginCreateFailed, this,
	        [](const QString& name, const QString& formatName, const QString& error)
	        {
		        auto title = QObject::tr("Couldn't create plugin") + ' ' + name;
		        if (!formatName.isEmpty())
			        title += QStringLiteral(" (") + formatName + ')';

		        QMessageBox::warning(nullptr, title, error);
	        });

	connect(&client, &EngineClient::engineLost, this,
	        []
	        {
		        QMessageBox::warning(nullptr, QObject::tr("The audio engine has stopped"),
				                     QObject::tr("The audio engine has stopped"));
	        });

	connect(pluginGraphEditor, &PluginGraphEditor::graphFileDropped, this, &MainWindow::openGraphFile);
	connect(&client.pluginGraphMirror(), &PluginGraphMirror::changed, this, &MainWindow::updateTitle);

	restoreGeometry(settings.value("mainWindowPos").toByteArray());
	restoreState(settings.value("mainWindowState").toByteArray());

	updateTitle();
}

//==============================================================================
void MainWindow::buildMenus()
{
	auto* fileMenu = menuBar()->addMenu(tr("&File"));

	fileMenu->addAction(tr("New"), QKeySequence::New,
	                    [this]
	                    {
		                    const auto create = [this]
		                    {
			                    client.newGraph();
		                    };
		                    if (graphIsDirty())
			                    promptSaveChanges(create);
		                    else
			                    create();
	                    });

	fileMenu->addAction(tr("Open..."), QKeySequence::Open,
	                    [this]
	                    {
		                    const auto file = QFileDialog::getOpenFileName(
		                        this, tr("Open graph"), QString{},
		                        tr("Filter graph files") + " (*" +
		                            QString::fromLatin1(GRAPH_FILE_SUFFIX) + ")");
		                    if (!file.isEmpty())
			                    openGraphFile(file);
	                    });

	recentFilesMenu = fileMenu->addMenu(tr("Open recent file"));
	recentFilesMenu->setEnabled(false);

	fileMenu->addAction(tr("Save"), QKeySequence::Save,
	                    [this]
	                    {
		                    if (QFileInfo(currentGraphFile()).isFile())
			                    saveToCurrentFile({});
		                    else
			                    saveGraphAs({});
	                    });

	fileMenu->addAction(tr("Save As..."), QKeySequence::SaveAs, [this] { saveGraphAs({}); });

	fileMenu->addSeparator();

	fileMenu->addAction(tr("Quit"), QKeySequence::Quit, this, &QWidget::close);

	auto* pluginsMenu = menuBar()->addMenu(tr("&Plugins"));

	pluginMenu = pluginsMenu->addMenu(tr("Create Plug-in"));

	pluginsMenu->addSeparator();

	pluginsMenu->addAction(tr("Delete All Plug-ins"), [this] { client.clearGraph(); });

	pluginsMenu->addAction(tr("Scan For New Plug-ins..."),
	                       [this]
	                       {
		                       switch (client.scanPlugins())
		                       {
		                       case 0:
			                       QMessageBox::warning(this, tr("Failed to start the plug-in scan"),
								                        tr("Couldn't reach the audio engine."));
			                       break;

		                       case 2:
			                       QMessageBox::information(
			                           this, tr("Plug-in scan already in progress"),
			                           tr("The plug-in list will update when the scan finishes."));
			                       break;

		                       default:
			                       break;
		                       }
	                       });

	auto* optionsMenu = menuBar()->addMenu(tr("&Options"));

	optionsMenu->addAction(tr("Edit the List of Available Plug-ins..."),
	                       QKeySequence(Qt::CTRL | Qt::Key_P),
	                       [this]
	                       {
		                       if (pluginListWindow == nullptr)
			                       pluginListWindow = new PluginListDialog(client, this);

		                       pluginListWindow->show();
		                       pluginListWindow->raise();
		                       pluginListWindow->activateWindow();
	                       });

	optionsMenu->addSeparator();

	optionsMenu->addAction(tr("Edit Graph Inputs/Outputs..."), [this] { showGraphIOEditor(); });

	doublePrecisionAction = optionsMenu->addAction(tr("Double Floating-Point Precision Rendering"));
	doublePrecisionAction->setCheckable(true);
	connect(doublePrecisionAction, &QAction::toggled, this,
	        [this](bool checked)
	        {
		        doublePrecisionEnabled = checked;
		        client.setDoublePrecision(checked);
	        });

	autoScaleAction = optionsMenu->addAction(tr("Auto-Scale Plug-in Windows"));
	autoScaleAction->setCheckable(true);
	connect(autoScaleAction, &QAction::toggled, this,
	        [this](bool checked)
	        {
		        autoScaleEnabled = checked;
		        client.setAutoScalePluginWindows(checked);
	        });

	optionsMenu->addSeparator();

	optionsMenu->addAction(tr("About..."),
	                       [this]
	                       {
		                       QMessageBox::about(
		                           this, tr("About"),
		                           tr("<h1>EffectBox</h1><p>A plug-in graph host.</p>"
								      "<p>The graph is processed by a separate audio engine "
								      "process; this window only edits it.</p>"));
	                       });

	auto* windowsMenu = menuBar()->addMenu(tr("&Windows"));

	windowsMenu->addAction(tr("All Windows Forward"), QKeySequence(Qt::CTRL | Qt::Key_W),
	                       [this]
	                       {
		                       for (QWidget* window : QApplication::topLevelWidgets())
		                       {
			                       window->raise();
			                       window->activateWindow();
		                       }
	                       });
}

void MainWindow::updatePluginMenu()
{
	pluginMenu->clear();

	for (const auto& plugin : client.plugins())
	{
		auto name = QString::fromStdString(plugin.name());
		if (!plugin.manufacturer().empty())
			name += QStringLiteral(" (") + QString::fromStdString(plugin.manufacturer()) + ')';

		pluginMenu->addAction(name,
		                      [this, plugin]
		                      {
			                      modeSwitch->setIndex(0);
			                      pluginGraphEditor->createPlugin(
			                          plugin, pluginGraphEditor->randomVisibleScenePosition());
		                      });
	}
}

void MainWindow::updateRecentFilesMenu()
{
	recentFilesMenu->clear();

	const auto files = settings.value("recentFilterGraphFiles").toStringList();
	int count = 0;

	for (const auto& file : files)
	{
		if (count >= 10 || !QFileInfo(file).isFile())
			continue;

		recentFilesMenu->addAction(QFileInfo(file).fileName(), [this, file] { openGraphFile(file); });
		++count;
	}

	recentFilesMenu->setEnabled(count > 0);
}

void MainWindow::refreshPluginListWindow()
{
	// The dialog refreshes itself on pluginListChanged; this only ensures it
	// exists and is shown.
	if (pluginListWindow != nullptr)
		pluginListWindow->raise();
}

//==============================================================================
void MainWindow::handleEngineConnected()
{
	const auto settings = client.getSettings();
	doublePrecisionEnabled = settings.doublePrecision;
	autoScaleEnabled = settings.autoScalePluginWindows;

	doublePrecisionAction->setChecked(doublePrecisionEnabled);
	autoScaleAction->setChecked(autoScaleEnabled);

	updatePluginMenu();
	updateRecentFilesMenu();
}

void MainWindow::openGraphFile(const QString& path)
{
	const auto load = [this, path]
	{
		QString error;

		if (client.loadGraph(path, error))
			addRecentFile(path);
		else
			QMessageBox::warning(this, tr("Failed to open file"), error);
	};

	if (graphIsDirty())
		promptSaveChanges(load);
	else
		load();
}

void MainWindow::promptSaveChanges(std::function<void()> proceed)
{
	if (savePromptOpen)
		return;

	savePromptOpen = true;

	const auto file = currentGraphFile();
	const auto documentTitle =
	    QFileInfo(file).isFile() ? QFileInfo(file).fileName() : tr("the current graph");

	auto* box = new QMessageBox(this);
	box->setWindowTitle(tr("Save changes?"));
	box->setText(tr("Do you want to save the changes you made to %1?").arg(documentTitle));
	box->setStandardButtons(QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel);
	box->setDefaultButton(QMessageBox::Save);

	connect(box, &QMessageBox::finished,
	        [this, box, proceed = std::move(proceed)](int result)
	        {
		        savePromptOpen = false;

		        switch (result)
		        {
		        case QMessageBox::Save:
			        if (QFileInfo(currentGraphFile()).isFile())
				        saveToCurrentFile(std::move(proceed));
			        else
				        saveGraphAs(std::move(proceed));
			        break;

		        case QMessageBox::Discard:
			        proceed();
			        break;

		        default:
			        break;
		        }
		        box->deleteLater();
	        });
	box->open();
}

void MainWindow::saveToCurrentFile(std::function<void()> onDone)
{
	const auto file = currentGraphFile();
	QString error;

	if (client.saveGraph(file, error))
	{
		if (onDone != nullptr)
			onDone();
	}
	else
	{
		QMessageBox::warning(this, tr("Failed to save file"), error);
	}
}

void MainWindow::saveGraphAs(std::function<void()> onDone)
{
	const auto file = QFileDialog::getSaveFileName(
	    this, tr("Save graph"), QFileInfo(currentGraphFile()).absolutePath(),
	    tr("Filter graph files") + " (*" + QString::fromLatin1(GRAPH_FILE_SUFFIX) + ")");

	if (file.isEmpty())
	{
		// The user cancelled: abort the follow-up action as well.
		return;
	}

	QString error;

	if (client.saveGraph(file, error))
	{
		if (onDone != nullptr)
			onDone();
	}
	else
	{
		QMessageBox::warning(this, tr("Failed to save file"), error);
	}
}

void MainWindow::addRecentFile(const QString& path)
{
	auto files = settings.value("recentFilterGraphFiles").toStringList();
	files.removeAll(path);
	files.prepend(path);
	files = files.mid(0, 10);

	settings.setValue("recentFilterGraphFiles", files);
	updateRecentFilesMenu();
}

void MainWindow::showGraphIOEditor()
{
	GraphIODialog editor(client);
	editor.exec();
}

void MainWindow::updateTitle()
{
	auto title = QApplication::applicationName();
	const auto file = currentGraphFile();

	if (QFileInfo(file).isFile())
		title = QFileInfo(file).fileName() + " - " + title;

	setWindowTitle(title);
}

QString MainWindow::currentGraphFile() const
{
	return QString::fromStdString(client.pluginGraphMirror().model().file());
}

bool MainWindow::graphIsDirty() const
{
	return client.pluginGraphMirror().isDirty();
}

//==============================================================================
void MainWindow::closeEvent(QCloseEvent* event)
{
	const auto doClose = [this, event]
	{
		client.closeAllPluginWindows();

		settings.setValue("mainWindowPos", saveGeometry());
		settings.setValue("mainWindowState", saveState());

		event->accept();
	};

	// The prompt's proceed() runs asynchronously, after this event is gone,
	// so it cannot accept() it. Instead it flags the close and calls
	// close() again; this second, live event closes unconditionally.
	if (closingAfterSavePrompt)
	{
		closingAfterSavePrompt = false;
		doClose();
		return;
	}

	if (graphIsDirty())
	{
		promptSaveChanges(
		    [this]
		    {
			    closingAfterSavePrompt = true;
			    close();
		    });
		event->ignore();
		return;
	}

	doClose();
}
