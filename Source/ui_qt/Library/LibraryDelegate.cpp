#include "LibraryDelegate.h"
#include <QPainter>
#include <QPainterPath>
#include "CoverCache.h"
#include "LibraryModel.h"
#include "LibraryTheme.h"

using namespace LibraryTheme;

enum
{
	CELL_PADDING = 10,
	TEXT_MARGIN = 8,
};

LibraryDelegate::LibraryDelegate(CoverCache* covers, const LibraryProxyModel* proxyModel, const LibraryModel* model, QObject* parent)
    : QStyledItemDelegate(parent)
    , m_covers(covers)
    , m_proxyModel(proxyModel)
    , m_model(model)
{
}

void LibraryDelegate::SetCoverWidth(int coverWidth)
{
	m_coverWidth = coverWidth;
}

QSize LibraryDelegate::GetCellSize(const QFont& font) const
{
	int textHeight = QFontMetrics(font).lineSpacing() * 2;
	return QSize(m_coverWidth + (CELL_PADDING * 2) + 8,
	             qRound(m_coverWidth * COVER_RATIO) + TEXT_MARGIN + textHeight + (CELL_PADDING * 2));
}

QSize LibraryDelegate::sizeHint(const QStyleOptionViewItem& option, const QModelIndex&) const
{
	return GetCellSize(option.font);
}

QString LibraryDelegate::GetTypeName(BootableUtils::BOOTABLE_TYPE type)
{
	switch(type)
	{
	case BootableUtils::PS2_ARCADE:
		return tr("Arcade");
	case BootableUtils::PS2_ELF:
		return tr("Homebrew");
	default:
		return tr("Disc");
	}
}

void LibraryDelegate::DrawCover(QPainter& painter, const QRectF& rect, const QPixmap& cover, const QString& title, BootableUtils::BOOTABLE_TYPE type)
{
	painter.save();
	painter.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
	QPainterPath shape;
	qreal radius = rect.width() * 0.04;
	shape.addRoundedRect(rect, radius, radius);

	if(!cover.isNull())
	{
		//Fills the shape; what sticks out is cut off
		QSizeF source = rect.size().scaled(cover.size(), Qt::KeepAspectRatio);
		QRectF sourceRect(QPointF((cover.width() - source.width()) / 2, (cover.height() - source.height()) / 2), source);
		painter.setClipPath(shape);
		painter.drawPixmap(rect, cover, sourceRect);
		painter.setClipping(false);
	}
	else
	{
		//The same color each time for the same title
		uint32 hash = 0;
		for(auto character : title)
			hash = (hash * 31) + character.unicode();
		int hue = static_cast<int>(hash % 360);
		QLinearGradient gradient(rect.topLeft(), rect.bottomRight());
		gradient.setColorAt(0, QColor::fromHsl(hue, 95, 78));
		gradient.setColorAt(1, QColor::fromHsl((hue + 40) % 360, 105, 34));
		painter.fillPath(shape, gradient);

		//Play's triangle
		qreal size = rect.width() * 0.62;
		QPointF center(rect.center().x(), rect.top() + (rect.height() * 0.72));
		QPainterPath triangle;
		triangle.moveTo(center + QPointF(0, -size * 0.45));
		triangle.lineTo(center + QPointF(size * 0.5, size * 0.42));
		triangle.lineTo(center + QPointF(-size * 0.5, size * 0.42));
		triangle.closeSubpath();
		painter.setPen(QPen(QColor(255, 255, 255, 26), rect.width() * 0.09, Qt::SolidLine, Qt::SquareCap, Qt::MiterJoin));
		painter.setBrush(Qt::NoBrush);
		painter.setClipPath(shape);
		painter.drawPath(triangle);
		painter.setClipping(false);

		qreal margin = rect.width() * 0.09;
		auto textRect = rect.adjusted(margin, margin * 1.2, -margin, -margin);
		auto font = painter.font();
		font.setBold(true);
		font.setPixelSize(qMax(9, qRound(rect.width() * 0.105)));
		painter.setFont(font);
		painter.setPen(TEXT);
		QTextOption option(Qt::AlignLeft | Qt::AlignTop);
		option.setWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
		//Long titles would run into the line below
		painter.save();
		painter.setClipRect(textRect.adjusted(0, 0, 0, -margin * 2));
		painter.drawText(textRect, title, option);
		painter.restore();

		font.setBold(false);
		font.setPixelSize(qMax(8, qRound(rect.width() * 0.075)));
		painter.setFont(font);
		painter.setPen(QColor(255, 255, 255, 170));
		painter.drawText(textRect, Qt::AlignLeft | Qt::AlignBottom, GetTypeName(type));
	}
	painter.setPen(QPen(QColor(255, 255, 255, 28), 1));
	painter.setBrush(Qt::NoBrush);
	painter.drawPath(shape);
	painter.restore();
}

void LibraryDelegate::paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const
{
	int row = m_proxyModel->mapToSource(index).row();
	if(row < 0) return;
	const auto& game = m_model->GetGame(row);
	auto title = m_model->GetTitle(row);

	painter->save();
	painter->setRenderHint(QPainter::Antialiasing);
	bool selected = option.state & QStyle::State_Selected;
	QRectF coverRect(option.rect.left() + qRound((option.rect.width() - m_coverWidth) / 2.0), option.rect.top() + CELL_PADDING,
	                 m_coverWidth, qRound(m_coverWidth * COVER_RATIO));
	QRectF cardRect(coverRect.left() - CELL_PADDING + 1, option.rect.top() + 1, m_coverWidth + (CELL_PADDING * 2) - 2, option.rect.height() - 2);
	if(selected || (option.state & QStyle::State_MouseOver))
	{
		painter->setPen(selected ? QPen(ACCENT, 2) : QPen(Qt::NoPen));
		painter->setBrush(selected ? RAISED : SURFACE);
		painter->drawRoundedRect(cardRect, 10, 10);
	}

	DrawCover(*painter, coverRect, m_covers->Find(game.discId), title, game.bootableType);

	//How well it's known to run
	for(const auto& state : game.states)
	{
		if(state.name.find("state") == std::string::npos) continue;
		painter->setPen(QPen(GROUND, 2));
		painter->setBrush(QColor("#" + QString::fromStdString(state.color)));
		painter->drawEllipse(QRectF(coverRect.right() - 20, coverRect.top() + 6, 14, 14));
	}

	QFontMetrics metrics(option.font);
	QRect textRect(qRound(coverRect.left()), qRound(coverRect.bottom()) + TEXT_MARGIN, m_coverWidth, metrics.lineSpacing());
	painter->setFont(option.font);
	painter->setPen(TEXT);
	painter->drawText(textRect, Qt::AlignLeft | Qt::AlignVCenter, metrics.elidedText(title, Qt::ElideRight, textRect.width()));
	textRect.translate(0, metrics.lineSpacing());
	painter->setPen(MUTED);
	auto played = LibraryModel::DescribeLastPlayed(game.lastBootedTime);
	painter->drawText(textRect, Qt::AlignLeft | Qt::AlignVCenter, metrics.elidedText(played, Qt::ElideRight, textRect.width()));
	painter->restore();
}
