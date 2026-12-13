#pragma once
// Frame rate.
//
// The game logic runs at a fixed 60 updates a second (Manager::Update, every dt is 1/60),
// so gameplay behaves the same at any frame rate. Drawing (Manager::Draw) runs as often as
// these settings allow and blends positions and animation between the last two updates,
// so frame rates above 60 look smoother instead of showing the same picture twice.

namespace FrameRate
{
    const double kUpdatesPerSecond = 60.0;

    struct Settings
    {
        int  limit = 0;         // most frames drawn per second; 0 = unlimited (main.cpp then rests the
                                // GPU 2/3 of each frame's time after it: about 60% busy)
        bool vsync = false;     // wait for the monitor's refresh (caps at its rate, no tearing)
    };
    Settings& GetSettings();

    // The screen's own cap (0 = none): the title, class select and the town (floor 0) set 60, the
    // dungeon floors 0. These screens gain nothing from more frames; the lower of this and the
    // player's FPS limit wins. Safe to call from the loading thread (TileMap::Generate).
    void  SetSceneCap(int fps);
    int   SceneCap();

    void  FrameDrawn(double seconds);   // main loop: once per drawn frame, with the current time
    float Fps();                        // frames drawn per second, measured
}
