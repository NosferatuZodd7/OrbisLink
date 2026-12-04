// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "orbislink/capture/stream_recorder.h"
#include "orbislink/qt/lifeline.h"

#include <QObject>
#include <QString>
#include <functional>
#include <memory>
#include <thread>

QT_BEGIN_NAMESPACE
class QTimer;
QT_END_NAMESPACE

namespace orbislink {

class VideoBridge;

// Screenshots and recordings of one Remote Play session, on this PC (not the
// console's own captures, which are another page). Each StreamController
// has one, so the two sessions at once capture separately.
//
// A screenshot is the picture on screen at the stream's full size, saved as
// PNG. A recording is the stream itself, as it arrives, in a Matroska file
// (StreamRecorder): the same quality as the stream, set by the resolution
// and bitrate settings.
class StreamCapture : public QObject
{
	Q_OBJECT
	// From start to the file closed, including while it waits for the first
	// keyframe.
	Q_PROPERTY(bool recording READ recording NOTIFY recordingChanged)
	// Started, but the console has not sent a keyframe yet: nothing written.
	Q_PROPERTY(bool recordingWaiting READ recordingWaiting NOTIFY recordingTick)
	Q_PROPERTY(int recordingSeconds READ recordingSeconds NOTIFY recordingTick)
	// The file being written ("" when none).
	Q_PROPERTY(QString recordingFile READ recordingFile NOTIFY recordingChanged)
	Q_PROPERTY(QString folder READ folder NOTIFY folderChanged)

public:
	explicit StreamCapture(VideoBridge *video, QObject *parent = nullptr);
	~StreamCapture() override;

	// What the session's tap feeds (StreamSession::setEncodedSink).
	std::shared_ptr<StreamRecorder> recorder() const { return recorder_; }
	// How to ask the console for a keyframe; called off the UI thread.
	void setKeyframeRequest(std::function<void()> request);
	// The folder from the settings; empty for the default one.
	void setFolder(const QString &folder);
	// Put in the file names (the console's name), so two sessions' files
	// tell apart.
	void setLabel(const QString &label) { label_ = label; }

	bool recording() const { return recording_; }
	bool recordingWaiting() const;
	int recordingSeconds() const;
	QString recordingFile() const { return recordingFile_; }
	QString folder() const;
	// Pictures/OrbisLink.
	static QString defaultFolder();

	Q_INVOKABLE void takeScreenshot();
	Q_INVOKABLE void toggleRecording();
	Q_INVOKABLE void startRecording();
	Q_INVOKABLE void stopRecording();
	Q_INVOKABLE void openFolder();
	// The session ended: a recording in course is closed.
	void sessionEnded();

signals:
	void recordingChanged();
	void recordingTick();
	void folderChanged();
	void notify(const QString &title, const QString &message, bool error);

private:
	// A new name in the folder, "OrbisLink <label> <date time>.<extension>"
	// (with " (2)" and so on when taken). With `reserve` the file is created
	// empty right away, so the name stays taken until it is written; empty
	// when no file could be created.
	QString newFilePath(const QString &extension, bool reserve = false) const;
	void tick();
	// Stops the recorder off the UI thread (it writes what is queued and the
	// file's index) and tells the result. `why` is set when the stop was
	// not asked for.
	void finishRecording(const QString &why);
	void reportStopped(const StreamRecorder::Summary &summary, const QString &why);
	void joinStopper();

	VideoBridge *video_ = nullptr;
	std::shared_ptr<StreamRecorder> recorder_;
	QString folder_;
	QString label_;
	bool recording_ = false;
	bool stopping_ = false;
	QString recordingFile_;
	QTimer *timer_ = nullptr;
	std::thread stopper_;
	// For results that come back from other threads after this is gone.
	LifelinePtr lifeline_ = std::make_shared<Lifeline>(this);
};

} // namespace orbislink
