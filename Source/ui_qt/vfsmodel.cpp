#include "vfsmodel.h"
#include "vfsmanagerdialog.h"
#include "core/Settings.h"

VFSModel::VFSModel(QObject* parent)
    : QAbstractTableModel(parent)
{
	SetupDevices();
}

int VFSModel::rowCount(const QModelIndex& /*parent*/) const
{
	return m_devices.size();
}

int VFSModel::columnCount(const QModelIndex& /*parent*/) const
{
	return 3;
}

QVariant VFSModel::data(const QModelIndex& index, int role) const
{
	if(role == Qt::DisplayRole)
	{
		const auto& device = m_devices.at(index.row());
		QString val;
		switch(index.column())
		{
		case 0:
			val = device->GetDeviceName();
			break;
		case 1:
			val = device->GetBindingType();
			break;
		case 2:
			val = device->GetBinding();
			break;
		}
		return QVariant(val);
	}
	return QVariant();
}

void VFSModel::SetupDevices()
{
	m_devices[0] = std::make_unique<CDirectoryDevice>("mc0", Play::Settings::MC0_DIRECTORY.key);
	m_devices[1] = std::make_unique<CDirectoryDevice>("mc1", Play::Settings::MC1_DIRECTORY.key);
	m_devices[2] = std::make_unique<CDirectoryDevice>("host", Play::Settings::HOST_DIRECTORY.key);
	m_devices[3] = std::make_unique<CCdrom0Device>();
	m_devices[4] = std::make_unique<CDirectoryDevice>("rom0", Play::Settings::ROM0_DIRECTORY.key);
}

bool VFSModel::setHeaderData(int section, Qt::Orientation orientation, const QVariant& value, int role)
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

QVariant VFSModel::headerData(int section, Qt::Orientation orientation, int role) const
{
	if(orientation == Qt::Horizontal)
	{
		if(role == Qt::DisplayRole)
		{
			if(section < m_h_header.size())
			{
				return m_h_header.at(section);
			}
		}
	}

	return QAbstractTableModel::headerData(section, orientation, role);
}

void VFSModel::DoubleClicked(const QModelIndex& modelIndex, QWidget* parent)
{
	const auto& device = m_devices.at(modelIndex.row());
	device->RequestModification(parent);
	emit QAbstractTableModel::dataChanged(index(modelIndex.row(), 0), index(modelIndex.row(), columnCount()));
}

void VFSModel::Save()
{
	for(int i = 0; i < m_devices.size(); i++)
	{
		m_devices.at(i)->Save();
	}
}
