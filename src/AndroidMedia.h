#pragma once

#include "MediaControls.h"

#include <QStringList>

// The Android side of the media controls: hands the state to org.kaiku.MediaBridge (Java), which runs the
// foreground service with the media notification and the MediaSession, and takes its button presses back.
class AndroidMediaSink : public MediaSink
{
public:
    // `controls` receives the system's buttons (it must outlive the app's event loop).
    void publish(const MediaState &state) override;
    static void registerNatives(MediaControls *controls);
    // The songs that come next ("title\tartist" each, at most a few), for the queue widget.
    static void publishQueue(const QStringList &upcoming);
};
