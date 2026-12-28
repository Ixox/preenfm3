# Pushing Images to the TFT from the USB Console

## Goal

Allow the browser console page to push a cropped 240×320 image to the preenfm3 TFT over the existing USB CDC console.

- Drag and drop a local image, or choose one with a file picker.
- Pan/zoom a fixed 3:4 viewfinder and send exactly the visible 240×320 crop.
- Display the image on the TFT, pausing normal UI drawing but keeping audio and the console running.
- Restore the normal UI explicitly with a button or `img off`.

No SD card, extra USB interface, extra framebuffer, or new large RAM buffer is required. The image is written directly into the existing 153,600-byte `tftMemory`.

## Protocol

New binary command:

```text
img 240 320 rgb565be 153600
```

Sequence:

1. The page sends the header line.
2. The device validates it, clears pending TFT actions, freezes the UI, and waits until DMA2D is idle.
3. The device replies `READY`.
4. The page sends exactly 153,600 bytes: raw big-endian RGB565, row-major 240×320.
5. The device writes directly into `tftMemory`, replies `OK`, marks the whole framebuffer dirty, and lets the existing SPI path push it.
6. The page button **Restore UI** sends `img off`; the device clears image mode and forces a full UI redraw.

Errors:

- `ERR busy` if another command or image transfer is active, or DMA2D does not become idle.
- `ERR img expects 240 320 rgb565be 153600` for a bad header.
- `ERR timeout` if no image bytes arrive for 2 s.
- `img off` is valid when the console is idle, whether or not an image is active.

The image bytes use the same color order as `shot`: raw panel bytes, big-endian RGB565. For example, yellow is `FF E0`.

## Firmware Changes

### `preen_lib/include/TftDisplay.h` and `preen_lib/src/display/TftDisplay.cpp`

Add a public method:

```cpp
void displayFullFrame();
```

Implementation:

```cpp
markAllDirty();
tftRefreshing_ = true;
nextDirtyRow_ = 0;
```

`pushToTft()`, `clearActions()`, and `setRefreshStatus()` are already public; no other TFT API change is needed.

### `firmware/src/platform/usb/usb_console.cpp` and `.h`

Add `img` and `img off` commands, plus a second state machine for image input:

- `IN_IMAGE_WAIT`: UI already frozen and TFT actions cleared. Wait for `PFM_IS_DMA2D_READY()`, then send `READY` and enter `IN_IMAGE_BODY`.
- `IN_IMAGE_BODY`: read raw bytes with `tud_cdc_read()` directly into `reinterpret_cast<uint8_t*>(tftMemory) + offset`. No line parsing while in this state.
- Expected size: 153,600 bytes (reuse the existing `kShotBytes` value).

On completion:

- call `preenfm3ConsoleImageShow()`,
- set `imageReady = true`,
- send `OK`.

On timeout or failure:

- release image mode,
- call `preenfm3ConsoleImageRelease()`,
- send `ERR timeout`.

Add accessors:

```cpp
bool usbConsoleImageHold();
bool usbConsoleImageReady();
```

Add `img` to `help`.

Accept `img` only when `outState == OUT_IDLE` and `inState == IN_IDLE`, so only one command is active at a time.

### `firmware/src/app/preenfm3.cpp`

Add hooks used by the console:

```cpp
extern "C" void preenfm3ConsoleImageBegin();   // tft.clearActions()
extern "C" void preenfm3ConsoleImageShow();    // tft.displayFullFrame()
extern "C" void preenfm3ConsoleImageRelease(); // tft.clearActions(); fmDisplay3.setRefreshStatus(21)
```

In `preenfm3Loop()`:

```cpp
bool shotHold  = usbConsoleHoldScreen();
bool imageHold = usbConsoleImageHold();

if (!shotHold && !imageHold) {
    // existing UI drawing and tft.processActions()
} else if (!shotHold && imageHold && usbConsoleImageReady()) {
    tft.pushToTft();
}
```

- `shotHold` keeps the existing screenshot freeze behavior: no UI and no TFT push.
- `imageHold` freezes the UI but pushes the uploaded frame. After all dirty rows are sent, `pushToTft()` returns false cheaply.
- On `img off`, force a full UI refresh with `fmDisplay3.setRefreshStatus(21)`.
- Keep audio, MIDI, encoders, and the console running while the image is displayed.

## HTML Page Changes

Extend `scripts/preenfm3-console.html` with an **Image to TFT** panel.

- Drop zone plus file picker; accepts PNG/JPEG/WebP.
- A 240×320 preview canvas showing the exact crop.
- Pan by dragging; zoom with the wheel or a slider; clamp the image so it always covers the viewfinder.
- Composite transparent areas on black.
- **Reset crop** button.
- **Send to TFT**:
  - Encode the 240×320 `ImageData` to big-endian RGB565:

    ```js
    const v = ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3);
    out[j++] = v >> 8;
    out[j++] = v & 0xFF;
    ```

  - Send `img 240 320 rgb565be 153600\n`.
  - Wait for `READY`.
  - Send the 153,600-byte body in chunks, respecting writer backpressure:

    ```js
    await writer.ready;
    await writer.write(chunk);
    ```

    Use about 256–1024 bytes per chunk.
  - Wait for `OK`, show progress, and disable other console commands while busy.
- **Restore UI**: send `img off\n`, wait for `OK`, and clear the image-mode indicator.
- Image mode is independent of the browser connection. If the page closes, the image stays on the TFT; reconnect and press **Restore UI** to return to the normal UI.
- `shot` still works. Screenshotting while an image is displayed captures the uploaded image.

## Validation

- Build and flash.
- Send a test pattern with known red/green/blue/yellow through the page. Confirm the TFT and a `shot` capture match.
- Drop a large photo, crop/zoom, upload, and check upload time.
- Confirm 6-channel USB audio capture has no overruns during the image transfer.
- Press **Restore UI** and confirm the normal UI fully redraws.
- Abort an upload mid-body or close the page. Confirm the device times out after 2 s, releases image mode, and the UI returns after reconnect or `img off`.
- Try `img` while a text command is in flight and while auto-status is active. Confirm it is refused with `ERR busy`.
- Confirm `Usb Audio = Off` still has the CDC console port (MIDI + CDC, no audio).
- Check flash/RAM use: no new large buffers; the image goes into the existing framebuffer.

## Tradeoffs

- The UI is unavailable while an image is displayed; **Restore UI** or `img off` is required.
- No double buffering: the panel may briefly show a partial or mixed frame during upload; a full refresh follows.
- Image upload takes roughly 0.3–1 s over the 32-byte CDC endpoints.
- Only a static 240×320 image is supported; no animation or video.
- `shot` and `img` are mutually exclusive in normal use; the page disables other buttons during upload.
- The image is not persisted across reboot.
- The crop is client-side only; the firmware always receives exactly 240×320.

## Out of Scope

- Images stored on the SD card or displayed after reboot.
- Animation, video, or partial-region updates.
- A draggable selection rectangle (the chosen UI is a fixed 3:4 viewfinder with pan/zoom).
- Browser-side image editing beyond crop, scale, and alpha compositing on black.