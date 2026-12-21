#include "savestatemanagerdialog.h"
#include <QDialogButtonBox>
#include <QLabel>
#include <QListWidget>
#include <QMessageBox>
#include <QPainter>
#include <QPushButton>
#include <QVBoxLayout>
#include "SessionController.h"
#include "states/StateInfo.h"

static const QSize g_thumbnailSize(160, 120);

enum
{
	USED_ROLE = Qt::UserRole,
	LOADABLE_ROLE,
	DETAILS_ROLE,
};

//The thumbnail, or the text when there is none, in a frame of the same size
static QIcon MakeSlotIcon(const std::vector<uint8>& thumbnail, const QString& text)
{
	QPixmap pixmap(g_thumbnailSize);
	pixmap.fill(Qt::black);
	QPainter painter(&pixmap);
	QImage image;
	if(!thumbnail.empty())
	{
		image.loadFromData(thumbnail.data(), static_cast<int>(thumbnail.size()), "BMP");
	}
	if(!image.isNull())
	{
		auto scaledImage = image.scaled(g_thumbnailSize, Qt::KeepAspectRatio, Qt::SmoothTransformation);
		painter.drawImage((pixmap.width() - scaledImage.width()) / 2, (pixmap.height() - scaledImage.height()) / 2, scaledImage);
	}
	else
	{
		painter.setPen(Qt::gray);
		painter.drawText(pixmap.rect(), Qt::AlignCenter, text);
	}
	painter.end();
	//Without this, the icon would be tinted when selected
	QIcon icon(pixmap);
	icon.addPixmap(pixmap, QIcon::Selected);
	return icon;
}

SaveStateManagerDialog::SaveStateManagerDialog(SessionController* session, QWidget* parent)
    : QDialog(parent)
    , m_session(session)
{
	setWindowTitle(tr("Save States for %1").arg(QString::fromStdString(m_session->GetCore().GetExecutableName())));

	auto layout = new QVBoxLayout(this);
	m_slotList = new QListWidget(this);
	m_slotList->setViewMode(QListView::IconMode);
	m_slotList->setMovement(QListView::Static);
	m_slotList->setResizeMode(QListView::Adjust);
	m_slotList->setIconSize(g_thumbnailSize);
	m_slotList->setGridSize(g_thumbnailSize + QSize(20, 50));
	layout->addWidget(m_slotList, 1);

	m_detailsLabel = new QLabel(this);
	m_detailsLabel->setWordWrap(true);
	m_detailsLabel->setTextFormat(Qt::PlainText);
	m_detailsLabel->setMinimumHeight(fontMetrics().lineSpacing() * 2);
	layout->addWidget(m_detailsLabel);

	auto buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
	m_loadButton = buttons->addButton(tr("Load"), QDialogButtonBox::ActionRole);
	m_saveButton = buttons->addButton(tr("Save"), QDialogButtonBox::ActionRole);
	m_deleteButton = buttons->addButton(tr("Delete"), QDialogButtonBox::ActionRole);
	m_loadButton->setObjectName("load");
	m_saveButton->setObjectName("save");
	m_deleteButton->setObjectName("delete");
	layout->addWidget(buttons);

	for(unsigned int slot = 0; slot < SessionController::STATE_SLOT_COUNT; slot++)
	{
		m_slotList->addItem(new QListWidgetItem());
		RefreshSlot(slot);
	}

	connect(m_slotList, &QListWidget::currentRowChanged, this, &SaveStateManagerDialog::UpdateSelection);
	connect(m_slotList, &QListWidget::itemActivated, this, &SaveStateManagerDialog::Load);
	connect(m_loadButton, &QPushButton::clicked, this, &SaveStateManagerDialog::Load);
	connect(m_saveButton, &QPushButton::clicked, this, &SaveStateManagerDialog::Save);
	connect(m_deleteButton, &QPushButton::clicked, this, &SaveStateManagerDialog::Delete);
	connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
	connect(m_session, &SessionController::StateSlotChanged, this, &SaveStateManagerDialog::RefreshSlot);
	//Errors show up in the status bar, behind this
	connect(m_session, &SessionController::Message, m_detailsLabel, &QLabel::setText);

	m_slotList->setCurrentRow(0);
	resize(960, 480);
}

void SaveStateManagerDialog::RefreshSlot(unsigned int slot)
{
	auto item = m_slotList->item(slot);
	if(!item) return;
	auto state = m_session->GetStateSlot(slot);
	StateInfo::INFO info;
	QString details = tr("Empty");
	if(state.used)
	{
		info = StateInfo::Read(state.path);
		if(!info.problem.empty())
		{
			details = QString::fromStdString(info.problem);
		}
		else if(info.build.empty())
		{
			details = tr("Saved by an old version of Play!.");
		}
		else
		{
			details = tr("Saved by Play! %1.").arg(QString::fromStdString(info.build));
		}
	}
	item->setText(tr("Slot %1\n%2").arg(slot).arg(state.description));
	item->setIcon(MakeSlotIcon(info.thumbnail, state.used ? tr("No picture") : tr("Empty")));
	item->setData(USED_ROLE, state.used);
	item->setData(LOADABLE_ROLE, state.used && info.problem.empty());
	item->setData(DETAILS_ROLE, details);
	if(static_cast<int>(slot) == m_slotList->currentRow()) UpdateSelection();
}

void SaveStateManagerDialog::UpdateSelection()
{
	auto item = m_slotList->currentItem();
	m_detailsLabel->setText(item ? item->data(DETAILS_ROLE).toString() : QString());
	m_saveButton->setEnabled(item != nullptr);
	m_loadButton->setEnabled(item && item->data(LOADABLE_ROLE).toBool());
	m_deleteButton->setEnabled(item && item->data(USED_ROLE).toBool());
}

void SaveStateManagerDialog::Save()
{
	auto item = m_slotList->currentItem();
	if(!item) return;
	int slot = m_slotList->currentRow();
	if(item->data(USED_ROLE).toBool())
	{
		auto answer = QMessageBox::question(this, windowTitle(), tr("Replace the state in slot %1?").arg(slot));
		if(answer != QMessageBox::Yes) return;
	}
	m_session->SaveState(slot);
}

void SaveStateManagerDialog::Load()
{
	auto item = m_slotList->currentItem();
	if(!item || !item->data(LOADABLE_ROLE).toBool()) return;
	m_session->LoadState(m_slotList->currentRow());
	accept();
}

void SaveStateManagerDialog::Delete()
{
	int slot = m_slotList->currentRow();
	if(slot < 0) return;
	auto answer = QMessageBox::question(this, windowTitle(), tr("Delete the state in slot %1? This can't be undone.").arg(slot));
	if(answer != QMessageBox::Yes) return;
	m_session->DeleteState(slot);
}
