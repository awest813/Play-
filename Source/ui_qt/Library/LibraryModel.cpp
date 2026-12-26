#include "LibraryModel.h"
#include <algorithm>
#include <QDateTime>
#include <QLocale>
#include "QStringUtils.h"

int LibraryModel::rowCount(const QModelIndex& parent) const
{
	return parent.isValid() ? 0 : static_cast<int>(m_games.size());
}

QVariant LibraryModel::data(const QModelIndex& index, int role) const
{
	if(!index.isValid() || (index.row() >= rowCount())) return QVariant();
	switch(role)
	{
	case Qt::DisplayRole:
	case Qt::ToolTipRole:
		return m_titles.at(index.row());
	default:
		return QVariant();
	}
}

void LibraryModel::SetGames(std::vector<BootablesDb::Bootable> games)
{
	beginResetModel();
	m_games = std::move(games);
	m_titles.clear();
	for(const auto& game : m_games)
	{
		m_titles.append(MakeTitle(game));
	}
	endResetModel();
}

const BootablesDb::Bootable& LibraryModel::GetGame(int row) const
{
	return m_games.at(row);
}

QString LibraryModel::GetTitle(int row) const
{
	return m_titles.at(row);
}

int LibraryModel::FindGame(const fs::path& path) const
{
	auto game = std::find_if(m_games.begin(), m_games.end(), [&](const auto& item) { return item.path == path; });
	return (game == m_games.end()) ? -1 : static_cast<int>(game - m_games.begin());
}

int LibraryModel::CountGames(int typeMask) const
{
	return static_cast<int>(std::count_if(m_games.begin(), m_games.end(), [&](const auto& item) { return (item.bootableType & typeMask) != 0; }));
}

QString LibraryModel::MakeTitle(const BootablesDb::Bootable& game)
{
	auto title = QString::fromStdString(game.title);
	//Until its title is known, a game has its file's name
	if(title.isEmpty() || (title == PathToQString(game.path.filename())))
	{
		return PathToQString(game.path.stem());
	}
	return title;
}

QString LibraryModel::DescribeLastPlayed(time_t time)
{
	if(time == 0) return tr("Never played");
	auto played = QDateTime::fromMSecsSinceEpoch(static_cast<qint64>(time) * 1000).date();
	auto days = played.daysTo(QDate::currentDate());
	if(days <= 0) return tr("Played today");
	if(days == 1) return tr("Played yesterday");
	if(days < 7) return tr("Played %1 days ago").arg(days);
	return tr("Played on %1").arg(QLocale().toString(played, QLocale::ShortFormat));
}

LibraryProxyModel::LibraryProxyModel(LibraryModel* model, QObject* parent)
    : QSortFilterProxyModel(parent)
    , m_model(model)
{
	m_collator.setCaseSensitivity(Qt::CaseInsensitive);
	setSourceModel(model);
	setDynamicSortFilter(true);
	sort(0);
}

void LibraryProxyModel::SetSearch(const QString& search)
{
	m_words = search.simplified().split(' ');
	m_words.removeAll(QString());
	invalidate();
}

void LibraryProxyModel::SetTypes(int types)
{
	m_types = types;
	invalidate();
}

void LibraryProxyModel::SetState(const QString& state)
{
	m_state = state.toStdString();
	invalidate();
}

void LibraryProxyModel::SetSort(SORT sort)
{
	m_sort = sort;
	invalidate();
}

bool LibraryProxyModel::filterAcceptsRow(int row, const QModelIndex&) const
{
	const auto& game = m_model->GetGame(row);
	if(!(game.bootableType & m_types)) return false;
	if(!m_state.empty() && std::none_of(game.states.begin(), game.states.end(), [&](const auto& state) { return state.name == m_state; }))
	{
		return false;
	}
	auto text = m_model->GetTitle(row) + '\n' + QString::fromStdString(game.discId) + '\n' + PathToQString(game.path.filename());
	return std::all_of(m_words.begin(), m_words.end(), [&](const QString& word) { return text.contains(word, Qt::CaseInsensitive); });
}

int LibraryProxyModel::CompareTitles(const QString& left, const QString& right) const
{
	//QCollator's numeric mode doesn't work in every locale. The titles are
	//compared part by part: text, number, text...
	auto takePart = [](const QString& title, qsizetype& position, bool number) {
		auto start = position;
		auto isDigit = [](QChar character) { return (character >= '0') && (character <= '9'); };
		while((position < title.size()) && (isDigit(title.at(position)) == number))
			position++;
		return title.mid(start, position - start);
	};
	qsizetype leftPosition = 0, rightPosition = 0;
	for(bool number = false; (leftPosition < left.size()) || (rightPosition < right.size()); number = !number)
	{
		auto leftPart = takePart(left, leftPosition, number);
		auto rightPart = takePart(right, rightPosition, number);
		int order = 0;
		if(number)
		{
			auto leftNumber = leftPart.toULongLong(), rightNumber = rightPart.toULongLong();
			order = (leftNumber > rightNumber) - (leftNumber < rightNumber);
		}
		else
		{
			order = m_collator.compare(leftPart, rightPart);
		}
		if(order != 0) return order;
	}
	return 0;
}

bool LibraryProxyModel::lessThan(const QModelIndex& left, const QModelIndex& right) const
{
	const auto& leftGame = m_model->GetGame(left.row());
	const auto& rightGame = m_model->GetGame(right.row());
	if((m_sort == SORT_PLAYED) && (leftGame.lastBootedTime != rightGame.lastBootedTime))
	{
		return leftGame.lastBootedTime > rightGame.lastBootedTime;
	}
	if(m_sort != SORT_ADDED)
	{
		int order = CompareTitles(m_model->GetTitle(left.row()), m_model->GetTitle(right.row()));
		if(order != 0) return order < 0;
	}
	//Newest first
	return left.row() > right.row();
}
