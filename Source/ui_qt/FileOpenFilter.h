#pragma once

#include <functional>
#include <QObject>
#include "filesystem_def.h"

//Installed on the application, passes on the files macOS asks it to open: from
//the Finder's "Open With", or dropped on the Dock's icon.
class FileOpenFilter : public QObject
{
	Q_OBJECT

public:
	using OpenCallback = std::function<void(const fs::path&)>;

	explicit FileOpenFilter(OpenCallback, QObject* parent = nullptr);

	bool eventFilter(QObject*, QEvent*) override;

private:
	OpenCallback m_callback;
};
