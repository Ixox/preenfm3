// preenFM3 simulator, see README.md.
#include <SDL3/SDL.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

#include "AlsaMidi.h"
#include "FrontPanel.h"
#include "SynthState.h"
#include "TftDisplay.h"
#include "leds.h"
#include "sim_hardware.h"

extern SynthState synthState;
extern "C" void preenfm3Init();

static const char* kUsage =
    "preenfm3_simulator [--sd folder] [--headless actions...]\n"
    "\n"
    "  --sd folder          folder used as the SD card\n"
    "  --headless           no window and no sound: do the actions below, in order\n"
    "  --press N            press a button: 1-6, 7 Menu, 8 <, 9 >, 10 Mixer, 11 Edit,\n"
    "                       12 Sequencer, 19 Back\n"
    "  --long N             long press\n"
    "  --hold N             keep a button down, until --release N\n"
    "  --turn E:T           turn the encoder E (1-6) by T notches\n"
    "  --note N             note on, on the selected instrument (note off: --off N)\n"
    "  --wait MS            let the synth run\n"
    "  --screenshot FILE    write the screen in a PNG file\n"
    "  --panel FILE         write the whole front panel in a PNG file\n";

static void check(bool ok, const char* what) {
    if (!ok) {
        fprintf(stderr, "%s: %s\n", what, SDL_GetError());
        exit(1);
    }
}

static void sendNote(int note, bool on) {
    // Channel 0 means all the channels.
    const int channel = synthState.mixerState_.instrumentState_[synthState.getCurrentTimbre()].midiChannel;
    const uint8_t bytes[3] = {(uint8_t)((on ? 0x90 : 0x80) | (channel > 0 ? channel - 1 : 0)), (uint8_t)note, (uint8_t)(on ? 100 : 0)};
    simMidiIn(bytes, 3);
}

static void boot(const std::string& sdFolder) {
    std::error_code error;
    std::filesystem::create_directories(std::filesystem::path(sdFolder) / "pfm3", error);
    if (!std::filesystem::is_directory(sdFolder)) {
        fprintf(stderr, "Cannot use the folder %s\n", sdFolder.c_str());
        exit(1);
    }
    simSetSdFolder(sdFolder.c_str());
    simHardwareInit();
    preenfm3Init();
    // The simulated control board has them.
    synthState.fullState_.midiConfigValue[MIDICONFIG_BACK_BUTTON] = 1;
    synthState.fullState_.midiConfigValue[MIDICONFIG_RGB_LEDS] = 1;
    leds.setRgb(true);
}

// ---------------------------------------------------------------------------
// Without window
// ---------------------------------------------------------------------------

static void run(double ms) {
    std::vector<float> audio;
    for (double done = 0; done < ms; done += BLOCK_SIZE * 1000.0 / PREENFM_FREQUENCY) {
        simRunBlock(audio);
        audio.clear();
        simMidiOut();
    }
}

static void saveScreen(const char* path) {
    SDL_Surface* surface =
        SDL_CreateSurfaceFrom(TFT_WIDTH, TFT_HEIGHT, SDL_PIXELFORMAT_RGB565, (void*)simScreen(), TFT_WIDTH * 2);
    check(surface != nullptr && SDL_SavePNG(surface, path), path);
    SDL_DestroySurface(surface);
}

static void savePanel(const char* path) {
    SDL_Surface* surface = SDL_CreateSurface(FrontPanel::kWidth, FrontPanel::kHeight, SDL_PIXELFORMAT_XRGB8888);
    SDL_Renderer* renderer = SDL_CreateSoftwareRenderer(surface);
    check(renderer != nullptr, "renderer");
    {
        FrontPanel panel(renderer);
        panel.draw();
        SDL_RenderPresent(renderer);
    }
    check(SDL_SavePNG(surface, path), path);
    SDL_DestroyRenderer(renderer);
    SDL_DestroySurface(surface);
}

static int badUsage(const std::string& what) {
    fprintf(stderr, "Wrong or incomplete option: %s\n\n%s", what.c_str(), kUsage);
    return 2;
}

static int runHeadless(const std::vector<std::string>& actions) {
    run(2000); // the start animation of the LEDs
    for (size_t i = 0; i < actions.size(); i += 2) {
        const std::string& action = actions[i];
        if (i + 1 >= actions.size()) {
            return badUsage(action);
        }
        const std::string& value = actions[i + 1];
        const int number = atoi(value.c_str());

        if (action == "--press" || action == "--long" || action == "--hold" || action == "--release") {
            if (number < 1 || number > NUMBER_OF_BUTTONS_MAX) {
                return badUsage(action + " " + value);
            }
            simSetButton(number - 1, action != "--release");
            run(action == "--long" ? 900 : 60);
            if (action == "--press" || action == "--long") {
                simSetButton(number - 1, false);
            }
            run(100);
        } else if (action == "--turn") {
            int encoder, notches;
            if (sscanf(value.c_str(), "%d:%d", &encoder, &notches) != 2 || encoder < 1 || encoder > NUMBER_OF_ENCODERS) {
                return badUsage(action + " " + value);
            }
            // One by one, so that there is no acceleration.
            for (int n = 0; n < abs(notches); n++) {
                simTurnEncoder(encoder - 1, notches > 0 ? 1 : -1);
                do {
                    run(5);
                } while (simEncodersMoving());
            }
            run(100);
        } else if (action == "--note" || action == "--off") {
            sendNote(number & 0x7f, action == "--note");
        } else if (action == "--wait") {
            run(number);
        } else if (action == "--screenshot") {
            saveScreen(value.c_str());
        } else if (action == "--panel") {
            savePanel(value.c_str());
        } else {
            return badUsage(action);
        }
    }
    return 0;
}

// ---------------------------------------------------------------------------
// With the window
// ---------------------------------------------------------------------------

// Keys are found by their position, so they work on any keyboard. The letters in
// the names below are those of a QWERTY keyboard.

// One octave, like a piano: white keys from F, black keys above.
static int noteOfKey(SDL_Scancode key) {
    static const SDL_Scancode keys[] = {
        SDL_SCANCODE_F, SDL_SCANCODE_T, SDL_SCANCODE_G, SDL_SCANCODE_Y, SDL_SCANCODE_H, SDL_SCANCODE_J, SDL_SCANCODE_I,
        SDL_SCANCODE_K, SDL_SCANCODE_O, SDL_SCANCODE_L, SDL_SCANCODE_P, SDL_SCANCODE_SEMICOLON, SDL_SCANCODE_APOSTROPHE};
    for (size_t k = 0; k < sizeof(keys) / sizeof(keys[0]); k++) {
        if (keys[k] == key) {
            return (int)k;
        }
    }
    return -1;
}

static int buttonOfKey(SDL_Scancode key) {
    // Same places as on the front panel: the letters are the left block, the
    // numpad is the right one.
    static const struct {
        SDL_Scancode key;
        int button;
    } keys[] = {
        {SDL_SCANCODE_A, 0},     {SDL_SCANCODE_S, 1},     {SDL_SCANCODE_D, 2},
        {SDL_SCANCODE_Z, 3},     {SDL_SCANCODE_X, 4},     {SDL_SCANCODE_C, 5},
        {SDL_SCANCODE_KP_4, 6},  {SDL_SCANCODE_KP_5, 7},  {SDL_SCANCODE_KP_6, 8},  // Menu, <, >
        {SDL_SCANCODE_KP_1, 9},  {SDL_SCANCODE_KP_2, 10}, {SDL_SCANCODE_KP_3, 11}, // Mixer, Edit, Seq
        {SDL_SCANCODE_Q, BACK_BUTTON_INDEX},
        {SDL_SCANCODE_BACKSPACE, BACK_BUTTON_INDEX},
    };
    for (const auto& k : keys) {
        if (k.key == key) {
            return k.button;
        }
    }
    if (key >= SDL_SCANCODE_1 && key <= SDL_SCANCODE_6) {
        return key - SDL_SCANCODE_1;
    }
    if (key >= SDL_SCANCODE_F1 && key <= SDL_SCANCODE_F12) {
        return key - SDL_SCANCODE_F1;
    }
    return -1;
}

static int runWindow() {
    check(SDL_Init(SDL_INIT_VIDEO), "SDL");
    SDL_Window* window;
    SDL_Renderer* renderer;
    check(SDL_CreateWindowAndRenderer("preenFM3 simulator", FrontPanel::kWidth, FrontPanel::kHeight, SDL_WINDOW_RESIZABLE, &window,
                                      &renderer),
          "window");
    SDL_SetRenderLogicalPresentation(renderer, FrontPanel::kWidth, FrontPanel::kHeight, SDL_LOGICAL_PRESENTATION_LETTERBOX);

    const int bytesPerSecond = (int)(PREENFM_FREQUENCY * 2 * sizeof(float));
    SDL_AudioStream* stream = nullptr;
    if (SDL_InitSubSystem(SDL_INIT_AUDIO)) {
        const SDL_AudioSpec spec = {SDL_AUDIO_F32, 2, (int)PREENFM_FREQUENCY};
        stream = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, nullptr, nullptr);
    }
    if (stream != nullptr) {
        SDL_ResumeAudioStreamDevice(stream);
    } else {
        fprintf(stderr, "No sound: %s\n", SDL_GetError());
    }
    AlsaMidi midi;
    if (!midi.open()) {
        fprintf(stderr, "No MIDI port: ALSA is not available\n");
    }

    {
        FrontPanel panel(renderer);
        std::vector<float> audio;
        int octave = 4;
        // Note played by each key, to stop the right one after an octave change.
        int playing[SDL_SCANCODE_COUNT];
        memset(playing, -1, sizeof(playing));
        uint64_t lastFrame = 0;
        const uint64_t start = SDL_GetTicks();
        uint64_t samples = 0;

        for (bool quit = false; !quit;) {
            SDL_Event event;
            while (SDL_PollEvent(&event)) {
                SDL_ConvertEventToRenderCoordinates(renderer, &event);
                panel.handleMouse(event);
                if (event.type == SDL_EVENT_QUIT) {
                    quit = true;
                } else if (event.type == SDL_EVENT_WINDOW_FOCUS_LOST) {
                    panel.releaseAll();
                    for (int& note : playing) {
                        if (note >= 0) {
                            sendNote(note, false);
                            note = -1;
                        }
                    }
                } else if ((event.type == SDL_EVENT_KEY_DOWN || event.type == SDL_EVENT_KEY_UP) && !event.key.repeat) {
                    const SDL_Scancode key = event.key.scancode;
                    const bool down = event.type == SDL_EVENT_KEY_DOWN;
                    // Leave the shortcuts of the desktop alone.
                    const bool shortcut = (event.key.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI)) != 0;
                    if (buttonOfKey(key) >= 0) {
                        if (!down || !shortcut) {
                            panel.setKey(buttonOfKey(key), down);
                        }
                    } else if (down && key == SDL_SCANCODE_PAGEUP && octave < 7) {
                        octave++;
                    } else if (down && key == SDL_SCANCODE_PAGEDOWN && octave > 0) {
                        octave--;
                    } else if (!down && playing[key] >= 0) {
                        sendNote(playing[key], false);
                        playing[key] = -1;
                    } else if (down && noteOfKey(key) >= 0 && !shortcut) {
                        playing[key] = octave * 12 + noteOfKey(key);
                        sendNote(playing[key], true);
                    }
                }
            }

            const std::vector<uint8_t> received = midi.receive();
            simMidiIn(received.data(), (int)received.size());

            // Keep 30 ms of sound ahead. Without sound, follow the clock of the PC.
            // At most 20 blocks, so that a slow PC still shows the window.
            for (int block = 0; block < 20; block++) {
                if (stream != nullptr ? SDL_GetAudioStreamQueued(stream) > bytesPerSecond * 3 / 100
                                      : samples > (SDL_GetTicks() - start) * PREENFM_FREQUENCY / 1000) {
                    break;
                }
                audio.clear();
                simRunBlock(audio);
                samples += BLOCK_SIZE;
                if (stream != nullptr) {
                    SDL_PutAudioStreamData(stream, audio.data(), (int)(audio.size() * sizeof(float)));
                }
                midi.send(simMidiOut());
            }

            if (SDL_GetTicks() - lastFrame >= 16) {
                lastFrame = SDL_GetTicks();
                panel.draw();
                SDL_RenderPresent(renderer);
            }
            SDL_Delay(1);
        }
    }
    SDL_DestroyAudioStream(stream);
    SDL_DestroyRenderer(renderer);
    SDL_DestroyWindow(window);
    SDL_Quit();
    return 0;
}

int main(int argc, char** argv) {
    std::string sdFolder = DEFAULT_SD_FOLDER;
    bool headless = false;
    std::vector<std::string> actions;
    for (int i = 1; i < argc; i++) {
        const std::string argument = argv[i];
        if (argument == "--help" || argument == "-h") {
            printf("%s", kUsage);
            return 0;
        } else if (argument == "--sd" && i + 1 < argc) {
            sdFolder = argv[++i];
        } else if (argument == "--headless") {
            headless = true;
        } else {
            actions.push_back(argument);
        }
    }
    if (!headless && !actions.empty()) {
        return badUsage(actions[0]);
    }
    boot(sdFolder);
    return headless ? runHeadless(actions) : runWindow();
}
