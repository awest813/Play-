#pragma once

#include <QDialog>
#include "ui_shared/CompatibilityReport.h"

//Shows the text of a compatibility report, to copy or save. Nothing is sent
//anywhere: the user posts it on the tracker.
class CompatibilityReportDialog : public QDialog
{
	Q_OBJECT

public:
	explicit CompatibilityReportDialog(const CompatibilityReport::GAME&, QWidget* parent = nullptr);

private:
	void Save();

	QString m_report;
};
