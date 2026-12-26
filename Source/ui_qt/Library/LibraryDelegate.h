#pragma once

#include <QStyledItemDelegate>
#include "ui_shared/BootablesDbClient.h"

class CoverCache;
class LibraryProxyModel;
class LibraryModel;

//Draws a game: its cover, title, and when it was played.
class LibraryDelegate : public QStyledItemDelegate
{
	Q_OBJECT

public:
	LibraryDelegate(CoverCache*, const LibraryProxyModel*, const LibraryModel*, QObject* parent);

	void SetCoverWidth(int);
	//The smallest a game's cell can be; cells are made wider to fill the row
	QSize GetCellSize(const QFont&) const;

	void paint(QPainter*, const QStyleOptionViewItem&, const QModelIndex&) const override;
	QSize sizeHint(const QStyleOptionViewItem&, const QModelIndex&) const override;

	//The game's cover, or one made from its title
	static void DrawCover(QPainter&, const QRectF&, const QPixmap&, const QString& title, BootableUtils::BOOTABLE_TYPE);
	static QString GetTypeName(BootableUtils::BOOTABLE_TYPE);

private:
	CoverCache* m_covers = nullptr;
	const LibraryProxyModel* m_proxyModel = nullptr;
	const LibraryModel* m_model = nullptr;
	int m_coverWidth = 150;
};
