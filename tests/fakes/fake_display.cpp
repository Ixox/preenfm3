// The screens run for real but draw nothing: the real drawing code drives the
// DMA2D with 32-bit addresses.
#include "FirmwareTftDisplay.h"

uint16_t tftMemory[TFT_WIDTH * TFT_HEIGHT];

TftAlgo::TftAlgo() {}
TftAlgo::~TftAlgo() {}

TftDisplay::TftDisplay() {
    bHasJustBeenCleared_ = false;
    currentActionStep_ = 0;
}
TftDisplay::~TftDisplay() {}
void TftDisplay::init(TftAlgo*) {}
void TftDisplay::processActions(uint8_t) {}
void TftDisplay::setCursor(uint8_t, uint16_t) {}
void TftDisplay::setCursorSmallChar(uint8_t, uint16_t) {}
void TftDisplay::setCursorInPixel(uint8_t, uint16_t) {}
void TftDisplay::pauseRefresh() {}
void TftDisplay::waitCycle(uint16_t) {}
void TftDisplay::restartRefreshTft() {}
void TftDisplay::setPaletteColor(uint8_t, uint32_t) {}
void TftDisplay::print(const char*) {}
bool TftDisplay::print(const char*, int) { return true; }
void TftDisplay::print(const char*, TFT_COLOR, TFT_COLOR) {}
void TftDisplay::printSpaceTillEndOfLine() {}
void TftDisplay::print(int) {}
void TftDisplay::print(char) {}
void TftDisplay::print(float) {}
void TftDisplay::print(char, TFT_COLOR, TFT_COLOR) {}
void TftDisplay::printSmallChars(const char*) {}
void TftDisplay::printSmallChars(const char*, int) {}
void TftDisplay::printSmallChar(char) {}
void TftDisplay::printSmallChar(int) {}
void TftDisplay::printFloatWithOneDecimal(float) {}
void TftDisplay::setDirtyArea(uint16_t, uint16_t) {}
void TftDisplay::drawHeader(TFT_COLOR) {}
void TftDisplay::drawButton(uint8_t, ButtonType, const char*, TFT_COLOR, uint8_t, uint8_t, TFT_COLOR) {}
void TftDisplay::drawButtonPair(uint8_t, uint8_t, uint8_t, uint8_t, uint8_t, TFT_COLOR) {}
void TftDisplay::clear(TFT_COLOR) {}
void TftDisplay::clearMixerValues() {}
void TftDisplay::clearMixerLabels() {}
void TftDisplay::fillArea(uint8_t, uint16_t, uint8_t, uint16_t, uint8_t) {}
void TftDisplay::oscilloRrefresh() {}
void TftDisplay::oscilloNewLowerFrequency(float) {}
void TftDisplay::oscilloRecord32Samples(float*) {}
void TftDisplay::setOscilloPosition(uint8_t, uint8_t) {}
void TftDisplay::setOscilloSize(uint8_t, uint8_t) {}
void TftDisplay::setOscilloTraceColor(TFT_COLOR) {}
void TftDisplay::setOscilloEnabled(bool) {}
void TftDisplay::setAlgoPosition(uint8_t, uint8_t) {}
void TftDisplay::drawAlgoTable(const uint8_t*) {}
void TftDisplay::drawLogo(const TftLogo*) {}
void TftDisplay::drawLogoAt(const TftLogo*, uint8_t, uint16_t) {}
void TftDisplay::highlightOperator(int) {}
void TftDisplay::eraseHighlightOperator(int) {}
void TftDisplay::highlightIM(uint8_t, uint8_t, uint8_t) {}
void TftDisplay::eraseHighlightIM(uint8_t, uint8_t, uint8_t) {}
void TftDisplay::highlightFeedback(uint8_t, uint8_t, uint8_t) {}
void TftDisplay::eraseHighlightFeedback(uint8_t, uint8_t, uint8_t) {}
void TftDisplay::clearAlgoFG() {}
void TftDisplay::printValueWithSpace(int) {}
void TftDisplay::printFloatWithSpace(float) {}
void TftDisplay::printStringWithSpace(const char*) {}

FirmwareTftDisplay::FirmwareTftDisplay() {}
FirmwareTftDisplay::~FirmwareTftDisplay() {}
void FirmwareTftDisplay::initWaveFormExt(int, const float*, int) {}
void FirmwareTftDisplay::additionalActions() {}
void FirmwareTftDisplay::drawCanvas(CanvasPainter*, uint8_t, uint16_t, uint16_t) {}
void FirmwareTftDisplay::releaseCanvas() {}
bool FirmwareTftDisplay::drawMeter(int, const Rect&, const MeterColors&, bool, const MeterLevel&, bool) { return false; }
void FirmwareTftDisplay::forgetMeters() {}
void FirmwareTftDisplay::clearActions() {}
void FirmwareTftDisplay::oscilloBgActionOperatorShape(int) {}
void FirmwareTftDisplay::oscilloBgActionEnvelope() {}
void FirmwareTftDisplay::oscilloBgActionLfo() {}
void FirmwareTftDisplay::oscilloBgActionSteps(const StepPicture&, bool) {}
void FirmwareTftDisplay::oscilloBgActionEffects(const EffectPicture&, bool) {}
void FirmwareTftDisplay::oscilloBgActionClear() {}
void FirmwareTftDisplay::oscilloBgSetEnvelope(float, float, float, float, float, float, float, float, int8_t, int8_t, int8_t, int8_t) {}
void FirmwareTftDisplay::oscilloBgSetLfoEnvelope(float, float, float, float, float, float, float, float) {}
void FirmwareTftDisplay::oscilloBgSetLfo(float, float, float, float, float) {}

// The colours of ParamCell.
uint16_t tftPalette565[NUMBER_OF_TFT_COLORS];
