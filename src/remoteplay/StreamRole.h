#pragma once

namespace mfplay::remoteplay
{

// Whether this PC plays the console or only shows its screen.
enum class StreamRole
{
    // The controllers, keyboard, mouse and microphone here play the console.
    Play,
    // Only the picture and the sound come here; the console is played with
    // the controllers connected to it, and nothing from this PC reaches it.
    ScreenOnly,
};

} // namespace mfplay::remoteplay
