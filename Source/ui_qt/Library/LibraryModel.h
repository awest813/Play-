#pragma once

#include <vector>
#include <QAbstractListModel>
#include <QCollator>
#include <QSortFilterProxyModel>
#include <QStringList>
#include "ui_shared/BootablesDbClient.h"

//The games in the library, in the order they were added.
class LibraryModel : public QAbstractListModel
{
	Q_OBJECT

public:
	using QAbstractListModel::QAbstractListModel;

	int rowCount(const QModelIndex& parent = QModelIndex()) const override;
	QVariant data(const QModelIndex&, int role = Qt::DisplayRole) const override;

	void SetGames(std::vector<BootablesDb::Bootable>);
	const BootablesDb::Bootable& GetGame(int row) const;
	QString GetTitle(int row) const;
	//-1 if it isn't there
	int FindGame(const fs::path&) const;
	int CountGames(int typeMask) const;

	//The title from the games database, or else the file's name
	static QString MakeTitle(const BootablesDb::Bootable&);
	//When it was played last, for example "Played yesterday"
	static QString DescribeLastPlayed(time_t);

private:
	std::vector<BootablesDb::Bootable> m_games;
	QStringList m_titles;
};

class LibraryProxyModel : public QSortFilterProxyModel
{
	Q_OBJECT

public:
	//Values are saved in the preferences
	enum SORT
	{
		SORT_TITLE,
		SORT_PLAYED,
		SORT_ADDED,
	};

	explicit LibraryProxyModel(LibraryModel*, QObject* parent = nullptr);

	//Every word searched for must be in the title, the serial number or the
	//file's name. Types are a mask of BootableUtils::BOOTABLE_TYPE. The state is
	//a label of the compatibility list; empty for any.
	void SetFilter(const QString& search, int types, const QString& state);
	void SetSort(SORT);

protected:
	bool filterAcceptsRow(int, const QModelIndex&) const override;
	bool lessThan(const QModelIndex&, const QModelIndex&) const override;

private:
	//"Game 2" comes before "Game 10"
	int CompareTitles(const QString&, const QString&) const;

	LibraryModel* m_model = nullptr;
	QCollator m_collator;
	QStringList m_words;
	int m_types = ~0;
	std::string m_state;
	SORT m_sort = SORT_TITLE;
};
