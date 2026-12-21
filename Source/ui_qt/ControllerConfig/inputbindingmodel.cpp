#include "inputbindingmodel.h"
#include <algorithm>
#include <cstdlib>
#include <QGuiApplication>
#include <QPalette>
#include "ControllerInfo.h"
#include "../input/InputBindingManager.h"

#define CONFIG_PREFIX ("input")
#define CONFIG_BINDING_TYPE ("bindingtype")

CInputBindingModel::CInputBindingModel(QObject* parent, CInputBindingManager* inputManager, uint32 padIndex)
    : QAbstractTableModel(parent)
    , m_inputManager(inputManager)
    , m_padIndex(padIndex)
    , m_activeRows(PS2::CControllerInfo::MAX_BUTTONS, false)
{
}

int CInputBindingModel::rowCount(const QModelIndex& /*parent*/) const
{
	return PS2::CControllerInfo::MAX_BUTTONS;
}

int CInputBindingModel::columnCount(const QModelIndex& /*parent*/) const
{
	return 3;
}

QVariant CInputBindingModel::data(const QModelIndex& index, int role) const
{
	if(role == Qt::DisplayRole)
	{
		auto binding = m_inputManager->GetBinding(m_padIndex, static_cast<PS2::CControllerInfo::BUTTON>(index.row()));
		switch(index.column())
		{
		case 0:
		{
			std::string str(PS2::CControllerInfo::m_buttonName[index.row()]);
			std::transform(str.begin(), str.end(), str.begin(), ::toupper);
			return QVariant(str.c_str());
		}
		break;
		case 1:
			return binding ? QVariant(binding->GetBindingTypeName()) : QVariant();
			break;
		case 2:
			return binding ? QVariant(binding->GetDescription(m_inputManager).c_str()) : QVariant();
			break;
		}
	}
	else if((role == Qt::BackgroundRole) && IsRowActive(index.row()))
	{
		return QGuiApplication::palette().brush(QPalette::Highlight);
	}
	else if((role == Qt::ForegroundRole) && IsRowActive(index.row()))
	{
		return QGuiApplication::palette().brush(QPalette::HighlightedText);
	}
	return QVariant();
}

bool CInputBindingModel::setHeaderData(int section, Qt::Orientation orientation, const QVariant& value, int role)
{
	if(orientation == Qt::Horizontal)
	{
		if(role == Qt::DisplayRole)
		{
			m_h_header.insert(section, value);
			return true;
		}
	}
	return QAbstractTableModel::setHeaderData(section, orientation, value, role);
}

QVariant CInputBindingModel::headerData(int section, Qt::Orientation orientation, int role) const
{
	if(orientation == Qt::Horizontal)
	{
		if(role == Qt::DisplayRole)
		{
			if(section < m_h_header.size())
				return m_h_header.at(section);
		}
	}

	return QAbstractTableModel::headerData(section, orientation, role);
}

void CInputBindingModel::Refresh()
{
	QAbstractTableModel::layoutChanged();
}

void CInputBindingModel::RefreshRow(const QModelIndex& modelIndex)
{
	emit QAbstractTableModel::dataChanged(index(modelIndex.row(), 0), index(modelIndex.row(), columnCount() - 1));
}

void CInputBindingModel::UpdateActiveRows()
{
	//Sticks don't rest exactly at the centre
	static const int32 axisCentre = 0x7F;
	static const int32 axisDeadZone = 0x20;
	for(int row = 0; row < rowCount(); row++)
	{
		auto button = static_cast<PS2::CControllerInfo::BUTTON>(row);
		int32 value = m_inputManager->GetBindingValue(m_padIndex, button);
		bool active = PS2::CControllerInfo::IsAxis(button) ? (std::abs(value - axisCentre) > axisDeadZone) : (value != 0);
		if(active == m_activeRows[row]) continue;
		m_activeRows[row] = active;
		emit dataChanged(index(row, 0), index(row, columnCount() - 1));
	}
}

bool CInputBindingModel::IsRowActive(int row) const
{
	return m_activeRows[row];
}
