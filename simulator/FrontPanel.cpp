#include "FrontPanel.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "TftDisplay.h"

// Places on panel.svg, centers for the buttons, encoders and LEDs.
static const float kScreenX = 92, kScreenY = 72;
static const float kButtonSize = 68;
static const float kKnobRadius = 47;
// panel_sprites.svg: cells of this size, and the pictures are twice as large.
static const float kCell = 80;
static const float kPictureScale = 2;
static const float kDragPixels = 8; // per notch
// Buttons 1 to 6 drawn at the bottom of the screen, in pixels of the TFT:
// two rows of three, 21 high, at y = 270 and 299.
static const int kTftButtonsY = 268, kTftButtonsRow2Y = 295;

enum Sprite { SPRITE_WHITE_DOWN, SPRITE_BLUE_DOWN, SPRITE_RED_DOWN, SPRITE_KEPT_DOWN, SPRITE_LED, SPRITE_KNOB_MARK };

struct ButtonPlace {
    int button;
    float x, y;
    Sprite down;
};
static const ButtonPlace kButtons[] = {
    {BACK_BUTTON_INDEX, 676, 412, SPRITE_RED_DOWN},
    {0, 676, 520, SPRITE_WHITE_DOWN},  {1, 784, 520, SPRITE_WHITE_DOWN},  {2, 892, 520, SPRITE_WHITE_DOWN},
    {3, 676, 628, SPRITE_WHITE_DOWN},  {4, 784, 628, SPRITE_WHITE_DOWN},  {5, 892, 628, SPRITE_WHITE_DOWN},
    {6, 1106, 520, SPRITE_BLUE_DOWN},  {7, 1212, 520, SPRITE_RED_DOWN},   {8, 1318, 520, SPRITE_RED_DOWN},
    {9, 1106, 628, SPRITE_BLUE_DOWN},  {10, 1212, 628, SPRITE_BLUE_DOWN}, {11, 1318, 628, SPRITE_BLUE_DOWN},
};

static void encoderCenter(int encoder, float& x, float& y) {
    x = 826 + 226.0f * (encoder % 3);
    y = 160 + 175.0f * (encoder / 3);
}

// The LEDs are on the left of the encoders.
static void ledCenter(int led, float& x, float& y) {
    encoderCenter(led, x, y);
    x -= 122;
}

static SDL_Texture* loadPicture(SDL_Renderer* renderer, const char* path) {
    SDL_Surface* surface = SDL_LoadPNG(path);
    SDL_Texture* texture = surface != nullptr ? SDL_CreateTextureFromSurface(renderer, surface) : nullptr;
    SDL_DestroySurface(surface);
    if (texture == nullptr) {
        fprintf(stderr, "%s: %s\n", path, SDL_GetError());
        exit(1);
    }
    return texture;
}

FrontPanel::FrontPanel(SDL_Renderer* renderer)
    : renderer_(renderer), mouseButton_(-1), dragEncoder_(-1), dragY_(0), wheel_(0) {
    memset(latched_, 0, sizeof(latched_));
    memset(key_, 0, sizeof(key_));
    memset(angle_, 0, sizeof(angle_));
    screen_ = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGB565, SDL_TEXTUREACCESS_STREAMING, TFT_WIDTH, TFT_HEIGHT);
    SDL_SetTextureScaleMode(screen_, SDL_SCALEMODE_NEAREST);
    panel_ = loadPicture(renderer, PANEL_FOLDER "/panel.png");
    sprites_ = loadPicture(renderer, PANEL_FOLDER "/panel_sprites.png");
}

FrontPanel::~FrontPanel() {
    SDL_DestroyTexture(screen_);
    SDL_DestroyTexture(panel_);
    SDL_DestroyTexture(sprites_);
}

void FrontPanel::sprite(int cell, float centerX, float centerY) {
    const float size = kCell * kPictureScale;
    const SDL_FRect source = {cell * size, 0, size, size};
    const SDL_FRect area = {centerX - kCell / 2, centerY - kCell / 2, kCell, kCell};
    SDL_RenderTexture(renderer_, sprites_, &source, &area);
}

void FrontPanel::draw() {
    // Clears the whole window, also the border around the panel.
    SDL_SetRenderDrawColor(renderer_, 0x1d, 0x1d, 0x1f, 255);
    SDL_RenderClear(renderer_);
    const SDL_FRect all = {0, 0, kWidth, kHeight};
    SDL_RenderTexture(renderer_, panel_, nullptr, &all);

    SDL_UpdateTexture(screen_, nullptr, simScreen(), TFT_WIDTH * 2);
    const SDL_FRect area = {kScreenX, kScreenY, TFT_WIDTH * 2, TFT_HEIGHT * 2};
    SDL_RenderTexture(renderer_, screen_, nullptr, &area);

    for (int e = 0; e < NUMBER_OF_ENCODERS; e++) {
        float x, y;
        encoderCenter(e, x, y);
        // It turns around the center of the knob, 45 below the top of its picture.
        const SDL_FRect source = {SPRITE_KNOB_MARK * kCell * kPictureScale, 0, 20 * kPictureScale, 30 * kPictureScale};
        const SDL_FRect mark = {x - 10, y - 45, 20, 30};
        const SDL_FPoint center = {10, 45};
        SDL_RenderTextureRotated(renderer_, sprites_, &source, &mark, angle_[e] * 15.0, &center, SDL_FLIP_NONE);
    }

    for (int led = 0; led < kLedCount; led++) {
        const uint32_t color = simLedColor(led);
        float level[3], brightest = 0;
        for (int c = 0; c < 3; c++) {
            // Low levels are already bright on a real LED.
            level[c] = SDL_min(((color >> (16 - 8 * c)) & 0xff) / 32.0f, 1.0f);
            level[c] = SDL_sqrtf(level[c]);
            brightest = SDL_max(brightest, level[c]);
        }
        if (brightest > 0) {
            float x, y;
            ledCenter(led, x, y);
            SDL_SetTextureColorModFloat(sprites_, level[0] / brightest, level[1] / brightest, level[2] / brightest);
            SDL_SetTextureAlphaModFloat(sprites_, brightest);
            sprite(SPRITE_LED, x, y);
        }
    }
    SDL_SetTextureColorMod(sprites_, 255, 255, 255);
    SDL_SetTextureAlphaMod(sprites_, 255);

    for (const ButtonPlace& b : kButtons) {
        if (b.button == mouseButton_ || latched_[b.button] || key_[b.button]) {
            sprite(b.down, b.x, b.y);
        }
        if (latched_[b.button]) {
            sprite(SPRITE_KEPT_DOWN, b.x, b.y);
        }
    }
}

int FrontPanel::buttonAt(float x, float y) const {
    for (const ButtonPlace& b : kButtons) {
        if (SDL_fabsf(x - b.x) < kButtonSize / 2 && SDL_fabsf(y - b.y) < kButtonSize / 2) {
            return b.button;
        }
    }
    const float tftX = (x - kScreenX) / 2, tftY = (y - kScreenY) / 2;
    if (tftX >= 0 && tftX < TFT_WIDTH && tftY >= kTftButtonsY && tftY < TFT_HEIGHT) {
        return (int)tftX / (TFT_WIDTH / 3) + (tftY >= kTftButtonsRow2Y ? 3 : 0);
    }
    return -1;
}

int FrontPanel::encoderAt(float x, float y) const {
    for (int e = 0; e < NUMBER_OF_ENCODERS; e++) {
        float cx, cy;
        encoderCenter(e, cx, cy);
        if ((x - cx) * (x - cx) + (y - cy) * (y - cy) < (kKnobRadius + 12) * (kKnobRadius + 12)) {
            return e;
        }
    }
    return -1;
}

void FrontPanel::updateButton(int button) {
    simSetButton(button, button == mouseButton_ || latched_[button] || key_[button]);
}

void FrontPanel::turn(int encoder, int notches) {
    angle_[encoder] += notches;
    simTurnEncoder(encoder, notches);
}

void FrontPanel::handleMouse(const SDL_Event& event) {
    switch (event.type) {
    case SDL_EVENT_MOUSE_BUTTON_DOWN: {
        const int button = buttonAt(event.button.x, event.button.y);
        if (event.button.button == SDL_BUTTON_RIGHT && button >= 0) {
            latched_[button] = !latched_[button];
            updateButton(button);
        } else if (event.button.button == SDL_BUTTON_LEFT) {
            if (button >= 0) {
                mouseButton_ = button;
                updateButton(button);
            } else {
                dragEncoder_ = encoderAt(event.button.x, event.button.y);
                dragY_ = event.button.y;
            }
        }
        break;
    }
    case SDL_EVENT_MOUSE_BUTTON_UP:
        if (event.button.button == SDL_BUTTON_LEFT) {
            const int button = mouseButton_;
            mouseButton_ = -1;
            dragEncoder_ = -1;
            if (button >= 0) {
                updateButton(button);
            }
        }
        break;
    case SDL_EVENT_MOUSE_MOTION:
        if (dragEncoder_ >= 0) {
            const int notches = (int)((dragY_ - event.motion.y) / kDragPixels);
            if (notches != 0) {
                dragY_ -= notches * kDragPixels;
                turn(dragEncoder_, notches);
            }
        }
        break;
    case SDL_EVENT_MOUSE_WHEEL: {
        const int encoder = encoderAt(event.wheel.mouse_x, event.wheel.mouse_y);
        if (encoder >= 0) {
            // A touchpad sends fractions of a notch.
            wheel_ += event.wheel.y;
            const int notches = (int)wheel_;
            wheel_ -= notches;
            if (notches != 0) {
                turn(encoder, notches);
            }
        }
        break;
    }
    }
}

void FrontPanel::setKey(int button, bool down) {
    key_[button] = down;
    updateButton(button);
}

void FrontPanel::releaseAll() {
    mouseButton_ = -1;
    dragEncoder_ = -1;
    memset(key_, 0, sizeof(key_));
    for (int b = 0; b < NUMBER_OF_BUTTONS_MAX; b++) {
        updateButton(b);
    }
}
