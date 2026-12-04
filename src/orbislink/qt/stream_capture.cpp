// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/qt/stream_capture.h"

#include "orbislink/common/log.h"
#include "orbislink/qt/frame_image.h"
#include "orbislink/qt/video_bridge.h"

#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QStandardPaths>
#include <QThreadPool>
#include <QTimer>
#include <QUrl>
#include <QVideoFrame>

namespace orbislink {

namespace {

// Characters Windows does not take in a file name, and control characters.
QString fileNamePart(const QString &text)
{
	QString out;
	for(const QChar c : text.trimmed())
	{
		if(c.unicode() < 32 || QStringLiteral("<>:\"/\\|?*").contains(c))
			out += QLatin1Char('-');
		else
			out += c;
	}
	// No trailing dots or spaces either (Windows drops them).
	while(out.endsWith(QLatin1Char('.')) || out.endsWith(QLatin1Char(' ')))
		out.chop(1);
	return out.left(40);
}

QString duration(qint64 ms)
{
	const qint64 seconds = ms / 1000;
	return QStringLiteral("%1:%2").arg(seconds / 60).arg(seconds % 60, 2, 10, QLatin1Char('0'));
}

} // namespace

StreamCapture::StreamCapture(VideoBridge *video, QObject *parent)
	: QObject(parent), video_(video), recorder_(std::make_shared<StreamRecorder>())
{
	timer_ = new QTimer(this);
	timer_->setInterval(500);
	connect(timer_, &QTimer::timeout, this, &StreamCapture::tick);
}

StreamCapture::~StreamCapture()
{
	lifeline_->cut();
	joinStopper();
	// Closing the application mid-recording: the file is finished here, so
	// it keeps its index and plays from start to end.
	if(recorder_->recording())
	{
		const StreamRecorder::Summary summary = recorder_->stop();
		if(!summary.files.empty())
			logInfo("Recording saved on exit: " + summary.files.back());
	}
}

void StreamCapture::setKeyframeRequest(std::function<void()> request)
{
	recorder_->setKeyframeRequest(std::move(request));
}

void StreamCapture::setFolder(const QString &folder)
{
	if(folder_ == folder)
		return;
	folder_ = folder;
	emit folderChanged();
}

QString StreamCapture::defaultFolder()
{
	QString pictures = QStandardPaths::writableLocation(QStandardPaths::PicturesLocation);
	if(pictures.isEmpty())
		pictures = QDir::homePath();
	return QDir(pictures).filePath(QStringLiteral("OrbisLink"));
}

QString StreamCapture::folder() const
{
	return folder_.trimmed().isEmpty() ? defaultFolder() : QDir::cleanPath(folder_.trimmed());
}

bool StreamCapture::recordingWaiting() const { return recording_ && !recorder_->writing(); }

int StreamCapture::recordingSeconds() const
{
	return recording_ ? static_cast<int>(recorder_->elapsedMs() / 1000) : 0;
}

QString StreamCapture::newFilePath(const QString &extension, bool reserve) const
{
	const QString stamp = QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd HH-mm-ss"));
	const QString label = fileNamePart(label_);
	const QString base = QStringLiteral("OrbisLink ") + (label.isEmpty() ? QString() : label + QLatin1Char(' ')) + stamp;
	const QDir dir(folder());
	for(int n = 1; n < 1000; ++n)
	{
		const QString path = dir.filePath(n == 1 ? base + QLatin1Char('.') + extension
												 : base + QStringLiteral(" (%1).").arg(n) + extension);
		if(!reserve)
		{
			if(!QFileInfo::exists(path))
				return path;
			continue;
		}
		// Created here, empty, and only if nothing has that name yet (one
		// step, so two screenshots in the same second cannot both pick it):
		// the picture is written into it later, on another thread, and until
		// then the name is taken.
		QFile file(path);
		if(file.open(QIODevice::WriteOnly | QIODevice::NewOnly))
			return path;
		if(!QFileInfo::exists(path))
			return QString(); // the folder cannot be written: no point trying other names
	}
	return QString();
}

void StreamCapture::takeScreenshot()
{
	const QVideoFrame frame = video_ ? video_->lastFrame() : QVideoFrame();
	if(!frame.isValid())
	{
		emit notify(tr("Screenshot"), tr("There is no picture to capture yet."), true);
		return;
	}
	if(!QDir().mkpath(folder()))
	{
		emit notify(tr("Screenshot"), tr("Could not create the folder %1.").arg(QDir::toNativeSeparators(folder())),
			true);
		return;
	}
	const QString path = newFilePath(QStringLiteral("png"), true);
	if(path.isEmpty())
	{
		emit notify(tr("Screenshot"),
			tr("Could not create a file in the folder %1.").arg(QDir::toNativeSeparators(folder())), true);
		return;
	}
	// Converting and compressing a 1080p picture takes a moment: off the
	// interface thread, so the picture does not stall.
	LifelinePtr lifeline = lifeline_;
	QThreadPool::globalInstance()->start([this, frame, path, lifeline]() {
		QString error;
		const bool ok = saveVideoFrameAsPng(frame, path, &error);
		// No picture: the empty file that held the name goes too.
		if(!ok)
			QFile::remove(path);
		lifeline->post([this, ok, path, error]() {
			if(ok)
			{
				logInfo("Screenshot saved: " + path.toStdString());
				emit notify(tr("Screenshot"), tr("Saved %1").arg(QFileInfo(path).fileName()), false);
			}
			else
			{
				logWarning("Screenshot failed: " + error.toStdString());
				emit notify(tr("Screenshot"), tr("The screenshot was not saved: %1").arg(error), true);
			}
		});
	});
}

void StreamCapture::toggleRecording()
{
	if(recording_)
		stopRecording();
	else
		startRecording();
}

void StreamCapture::startRecording()
{
	if(recording_)
		return;
	if(stopping_)
	{
		emit notify(tr("Recording"), tr("The previous recording is still being saved. Try again in a moment."),
			false);
		return;
	}
	const QString dir = folder();
	if(!QDir().mkpath(dir))
	{
		emit notify(tr("Recording"), tr("Could not create the folder %1.").arg(QDir::toNativeSeparators(dir)), true);
		return;
	}
	const QString path = newFilePath(QStringLiteral("mkv"));
	std::string error;
	if(!recorder_->start(path.toUtf8().toStdString(), &error))
	{
		QString text;
		if(error == "no stream")
			text = tr("There is no Remote Play session to record. Connect to the console first.");
		else if(error == "low disk space")
			text = tr("Less than 1 GB is free in %1: the recording did not start.").arg(QDir::toNativeSeparators(dir));
		else
			text = tr("The recording did not start: %1").arg(QString::fromStdString(error));
		emit notify(tr("Recording"), text, true);
		return;
	}
	recording_ = true;
	recordingFile_ = path;
	timer_->start();
	logInfo("Recording started: " + path.toStdString());
	emit recordingChanged();
	emit recordingTick();
}

void StreamCapture::stopRecording()
{
	if(recording_)
		finishRecording(QString());
}

void StreamCapture::sessionEnded()
{
	if(recording_)
		finishRecording(tr("The session ended."));
}

void StreamCapture::openFolder()
{
	QDir().mkpath(folder());
	QDesktopServices::openUrl(QUrl::fromLocalFile(folder()));
}

void StreamCapture::tick()
{
	if(!recording_)
		return;
	if(recorder_->stoppedByItself())
	{
		finishRecording(QString());
		return;
	}
	emit recordingTick();
}

void StreamCapture::finishRecording(const QString &why)
{
	recording_ = false;
	recordingFile_.clear();
	timer_->stop();
	emit recordingChanged();
	emit recordingTick();

	// The recorder writes what is still queued and the file's index: that
	// can take a moment on a slow disk, so not on the interface thread.
	joinStopper();
	stopping_ = true;
	std::shared_ptr<StreamRecorder> recorder = recorder_;
	LifelinePtr lifeline = lifeline_;
	stopper_ = std::thread([this, recorder, lifeline, why]() {
		const StreamRecorder::Summary summary = recorder->stop();
		lifeline->post([this, summary, why]() {
			stopping_ = false;
			reportStopped(summary, why);
		});
	});
}

void StreamCapture::joinStopper()
{
	if(stopper_.joinable())
		stopper_.join();
}

void StreamCapture::reportStopped(const StreamRecorder::Summary &summary, const QString &why)
{
	QStringList names;
	for(const std::string &file : summary.files)
		names << QFileInfo(QString::fromUtf8(file.c_str())).fileName();
	QString saved = names.join(QStringLiteral(", "));
	QString extra;
	if(summary.dropped > 0)
		extra = QLatin1Char(' ')
			+ tr("%n samples were dropped because the disk did not keep up.", nullptr, static_cast<int>(summary.dropped));

	switch(summary.reason)
	{
		case StreamRecorder::StopReason::LowDisk:
			emit notify(tr("Recording"),
				(names.isEmpty() ? tr("Recording stopped: less than 1 GB left on the disk.")
								 : tr("Recording stopped: less than 1 GB left on the disk. Saved %1.").arg(saved))
					+ extra,
				true);
			return;
		case StreamRecorder::StopReason::WriteError:
			emit notify(tr("Recording"),
				tr("Recording stopped: the file could not be written (%1).").arg(QString::fromStdString(summary.error))
					+ (names.isEmpty() ? QString() : QLatin1Char(' ') + tr("Saved up to there: %1.").arg(saved)),
				true);
			return;
		case StreamRecorder::StopReason::InternalError:
			emit notify(tr("Recording"),
				tr("Recording stopped because of an internal error (%1).").arg(QString::fromStdString(summary.error))
					+ (names.isEmpty() ? QString() : QLatin1Char(' ') + tr("Saved up to there: %1.").arg(saved)),
				true);
			return;
		case StreamRecorder::StopReason::None:
		case StreamRecorder::StopReason::Requested:
			break;
	}
	if(names.isEmpty())
	{
		emit notify(tr("Recording"), (why.isEmpty() ? QString() : why + QLatin1Char(' '))
			+ tr("Nothing was recorded: no picture arrived from the console."), false);
		return;
	}
	emit notify(tr("Recording"), (why.isEmpty() ? QString() : why + QLatin1Char(' '))
		+ tr("Saved %1 (%2).").arg(saved, duration(summary.durationMs)) + extra, false);
}

} // namespace orbislink
