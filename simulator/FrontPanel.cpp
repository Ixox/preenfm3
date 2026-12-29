#include "FrontPanel.h"

#include <cmath>
#include <cstring>

#include "TftDisplay.h"

static const float kScreenX = 24, kScreenY = 20;
static const float kButtonW = 84, kButtonH = 38;
static const float kKnobRadius = 44;
static const float kDragPixels = 8; // per notch

struct ButtonPlace {
    int button;
    float x, y;
    uint32_t color;
    const char* label;
};
static const ButtonPlace kButtons[] = {
    {BACK_BUTTON_INDEX, 536, 330, 0xc0282c, "BACK"},
    {0, 536, 450, 0x202020, "1"},      {1, 640, 450, 0x202020, "2"},
    {2, 744, 450, 0x202020, "3"},      {3, 536, 540, 0x202020, "4"},
    {4, 640, 540, 0x202020, "5"},      {5, 744, 540, 0x202020, "6"},
    {6, 852, 450, 0x2070c0, "MENU"},   {7, 946, 450, 0x8a8378, "<"},      {8, 1040, 450, 0x8a8378, ">"},
    {9, 852, 540, 0x2070c0, "MIXER"}, {10, 946, 540, 0x2070c0, "EDIT"},
    {11, 1040, 540, 0x2070c0, "SEQ"},
};

static void encoderCenter(int encoder, float& x, float& y) {
    x = 620 + 180.0f * (encoder % 3);
    y = 90 + 130.0f * (encoder / 3);
}

FrontPanel::FrontPanel(SDL_Renderer* renderer)
    : renderer_(renderer), mouseButton_(-1), dragEncoder_(-1), dragY_(0), wheel_(0) {
    memset(latched_, 0, sizeof(latched_));
    memset(key_, 0, sizeof(key_));
    memset(angle_, 0, sizeof(angle_));
    screen_ = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGB565, SDL_TEXTUREACCESS_STREAMING, TFT_WIDTH, TFT_HEIGHT);
    SDL_SetTextureScaleMode(screen_, SDL_SCALEMODE_NEAREST);
}

FrontPanel::~FrontPanel() {
    SDL_DestroyTexture(screen_);
}

void FrontPanel::fill(float x, float y, float w, float h, uint32_t color) {
    SDL_SetRenderDrawColor(renderer_, (color >> 16) & 0xff, (color >> 8) & 0xff, color & 0xff, 255);
    const SDL_FRect rect = {x, y, w, h};
    SDL_RenderFillRect(renderer_, &rect);
}

void FrontPanel::circle(float x, float y, float radius, uint32_t color) {
    for (float dy = -radius; dy <= radius; dy += 1.0f) {
        const float dx = sqrtf(radius * radius - dy * dy);
        fill(x - dx, y + dy, dx * 2, 1, color);
    }
}

void FrontPanel::text(float centerX, float y, float scale, uint32_t color, const char* string) {
    SDL_SetRenderDrawColor(renderer_, (color >> 16) & 0xff, (color >> 8) & 0xff, color & 0xff, 255);
    SDL_SetRenderScale(renderer_, scale, scale);
    SDL_RenderDebugText(renderer_, centerX / scale - strlen(string) * 4.0f, y / scale, string);
    SDL_SetRenderScale(renderer_, 1, 1);
}

void FrontPanel::draw() {
    // Clears the whole window, also the border around the panel.
    SDL_SetRenderDrawColor(renderer_, 0xd8, 0xd0, 0xc0, 255);
    SDL_RenderClear(renderer_);

    SDL_UpdateTexture(screen_, nullptr, simScreen(), TFT_WIDTH * 2);
    fill(kScreenX - 8, kScreenY - 8, TFT_WIDTH * 2 + 16, TFT_HEIGHT * 2 + 16, 0x101010);
    const SDL_FRect area = {kScreenX, kScreenY, TFT_WIDTH * 2, TFT_HEIGHT * 2};
    SDL_RenderTexture(renderer_, screen_, nullptr, &area);

    for (int e = 0; e < NUMBER_OF_ENCODERS; e++) {
        float x, y;
        encoderCenter(e, x, y);
        circle(x, y, kKnobRadius, 0x101860);
        circle(x, y, kKnobRadius - 7, 0x2838a8);
        const float angle = angle_[e] * 3.14159265f / 12;
        circle(x + sinf(angle) * 26, y - cosf(angle) * 26, 5, 0xffffff);
    }

    for (const ButtonPlace& b : kButtons) {
        const bool down = b.button == mouseButton_ || latched_[b.button] || key_[b.button];
        fill(b.x - 3, b.y - 3, kButtonW + 6, kButtonH + 6, latched_[b.button] ? 0xffa000 : 0x908878);
        fill(b.x, b.y, kButtonW, kButtonH, down ? 0xf0f0f0 : b.color);
        text(b.x + kButtonW / 2, b.y + 12, 1.75f, down ? 0x000000 : 0xffffff, b.label);
        if (b.button < kLedCount) {
            const uint32_t led = simLedColor(b.button);
            uint32_t color = 0;
            for (int shift = 0; shift <= 16; shift += 8) {
                // Low levels are already bright on a real LED.
                const float level = ((led >> shift) & 0xff) / 32.0f;
                color |= (uint32_t)(255 * sqrtf(level < 1 ? level : 1)) << shift;
            }
            circle(b.x + kButtonW / 2, b.y - 17, 8, 0x605848);
            circle(b.x + kButtonW / 2, b.y - 17, 6, color);
        }
    }
    text(830, 628, 1, 0x605848, "Wheel or drag: encoders - Right click: keep a button down - Letters: notes");
}

int FrontPanel::buttonAt(float x, float y) const {
    for (const ButtonPlace& b : kButtons) {
        if (x >= b.x && x < b.x + kButtonW && y >= b.y && y < b.y + kButtonH) {
            return b.button;
        }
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
