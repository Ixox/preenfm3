#ifndef FRONT_PANEL_H_
#define FRONT_PANEL_H_

#include <SDL3/SDL.h>

#include "sim_hardware.h"

// Draws the synth and turns the mouse into buttons and encoders.
class FrontPanel {
public:
    static const int kWidth = 1400;
    static const int kHeight = 800;

    explicit FrontPanel(SDL_Renderer* renderer);
    ~FrontPanel();

    void draw();

    // The coordinates of the event must be those of the panel.
    void handleMouse(const SDL_Event& event);
    // A button pressed from somewhere else (computer keyboard).
    void setKey(int button, bool down);
    void releaseAll();

private:
    int buttonAt(float x, float y) const;
    int encoderAt(float x, float y) const;
    void updateButton(int button);
    void turn(int encoder, int notches);
    void sprite(int cell, float centerX, float centerY);

    SDL_Renderer* renderer_;
    SDL_Texture* screen_;
    SDL_Texture* panel_;
    SDL_Texture* sprites_;
    int mouseButton_;
    int dragEncoder_;
    float dragY_;
    float wheel_;
    bool latched_[NUMBER_OF_BUTTONS_MAX];
    bool key_[NUMBER_OF_BUTTONS_MAX];
    int angle_[NUMBER_OF_ENCODERS];
};

#endif
