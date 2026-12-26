#pragma once

#include <QString>
#include <QWidget>

/**
 * A two-position segmented switch: two labeled halves in a pill, with
 * a highlighted indicator over the selected one. Clicking a half selects
 * it; the switch is only a control — it holds no state beyond the index.
 */
class ModeSwitch final : public QWidget
{
	Q_OBJECT
public:
	ModeSwitch(const QString& first, const QString& second, QWidget* parent = nullptr);

	int index() const { return _index; }

	/** Selects a position (0 or 1); emits indexChanged only on change. */
	void setIndex(int index);

	QSize sizeHint() const override;

signals:
	void indexChanged(int index);

protected:
	void paintEvent(QPaintEvent* event) override;
	void mousePressEvent(QMouseEvent* event) override;

private:
	int segmentWidth() const;

	QString _first;
	QString _second;
	int _index = 0;
	int _padding = 12;
	int _height = 32;
};
