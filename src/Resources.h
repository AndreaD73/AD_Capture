#pragma once

// IDs of the resources embedded in the executable (AD_Capture.rc): the 30
// launch frames and the sound, same approach as the WIC/GDI binaries already
// used elsewhere: a single distributed file, no assets folder alongside.
#define IDR_FRAME_FIRST 200
#define IDR_FRAME_COUNT 30
// IDR_FRAME_FIRST + index (0..29): no 30 individual names to keep in
// sync between this header and Animation.cpp, just one base number.
#define IDR_SOUND_LANCIO 300
