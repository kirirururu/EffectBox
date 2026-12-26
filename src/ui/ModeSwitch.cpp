#include "ModeSwitch.h"

#include <QFontMetrics>
#include <QMouseEvent>
#include <QPainter>

#include <algorithm>

ModeSwitch::ModeSwitch(const QString& first, const QString& second, QWidget* parent)
    : QWidget(parent), _first(first), _second(second)
{
	setFixedSize(2 * segmentWidth(), _height);
}

QSize ModeSwitch::sizeHint() const
{
	return {2 * segmentWidth(), _height};
}

void ModeSwitch::setIndex(int index)
{
	if (index == _index || index < 0 || index > 1)
		return;

	_index = index;
	update();
	emit indexChanged(_index);
}

int ModeSwitch::segmentWidth() const
{
	const QFontMetrics metrics(font());
	return std::max(metrics.horizontalAdvance(_first), metrics.horizontalAdvance(_second)) +
	       2 * _padding;
}

void ModeSwitch::paintEvent(QPaintEvent*)
{
	const auto half = rect().width() / 2;

	QPainter painter(this);
	painter.setRenderHint(QPainter::Antialiasing);

	painter.setPen(palette().color(QPalette::Mid));
	painter.setBrush(palette().color(QPalette::Window));
	painter.drawRoundedRect(rect(), _height / 3.0, _height / 3.0);

	painter.setPen(Qt::NoPen);
	painter.setBrush(palette().color(QPalette::Highlight));
	painter.drawRoundedRect(QRect(_index * half, 0, half, _height), _height / 3.0, _height / 3.0);

	painter.setPen(palette().color(QPalette::Text));
	painter.drawText(QRect(0, 0, half, _height), Qt::AlignCenter, _first);
	painter.drawText(QRect(half, 0, half, _height), Qt::AlignCenter, _second);

	// The active label is drawn over again in the highlighted-text colour.
	painter.setPen(palette().color(QPalette::HighlightedText));
	if (_index == 0)
		painter.drawText(QRect(0, 0, half, _height), Qt::AlignCenter, _first);
	else
		painter.drawText(QRect(half, 0, half, _height), Qt::AlignCenter, _second);
}

void ModeSwitch::mousePressEvent(QMouseEvent* event)
{
	setIndex(event->pos().x() < rect().width() / 2 ? 0 : 1);
}
