#include "EngineClient.h"
#include "MainWindow.h"

#include <QApplication>
#include <QDir>
#include <QFileInfo>
#include <QMessageBox>

int main(int argc, char* argv[])
{
	QApplication app(argc, argv);
	QCoreApplication::setApplicationName("EffectBox");
	QCoreApplication::setOrganizationName("kiriru");

	EngineClient client;

	// A graph file can be passed on the command line; it's opened once the
	// engine is connected.
	QString fileToOpen;

	for (const auto& arg : app.arguments())
	{
		const auto candidate = QFileInfo(QDir::current().filePath(arg));

		if (candidate.isFile() &&
		    candidate.suffix() == QStringLiteral("filtergraph"))
		{
			fileToOpen = candidate.absoluteFilePath();
			break;
		}
	}

	MainWindow window(client, std::move(fileToOpen));

	if (!client.launch())
	{
		QMessageBox::critical(
		    &window, QObject::tr("Couldn't start the audio engine"),
		    QObject::tr("Close the application and start it again."));
		return 1;
	}

	window.show();
	return app.exec();
}
