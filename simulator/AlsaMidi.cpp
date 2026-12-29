#include "AlsaMidi.h"

#include <alsa/asoundlib.h>

AlsaMidi::AlsaMidi() : seq_(nullptr), decoder_(nullptr), encoder_(nullptr), port_(-1) {}

AlsaMidi::~AlsaMidi() {
    if (decoder_ != nullptr) {
        snd_midi_event_free(decoder_);
    }
    if (encoder_ != nullptr) {
        snd_midi_event_free(encoder_);
    }
    if (seq_ != nullptr) {
        snd_seq_close(seq_);
    }
}

bool AlsaMidi::open() {
    if (snd_seq_open(&seq_, "default", SND_SEQ_OPEN_DUPLEX, SND_SEQ_NONBLOCK) < 0) {
        seq_ = nullptr;
        return false;
    }
    snd_seq_set_client_name(seq_, "preenFM3 simulator");
    port_ = snd_seq_create_simple_port(
        seq_, "MIDI",
        SND_SEQ_PORT_CAP_READ | SND_SEQ_PORT_CAP_SUBS_READ | SND_SEQ_PORT_CAP_WRITE | SND_SEQ_PORT_CAP_SUBS_WRITE,
        SND_SEQ_PORT_TYPE_MIDI_GENERIC | SND_SEQ_PORT_TYPE_SYNTHESIZER);
    if (port_ < 0 || snd_midi_event_new(512, &decoder_) < 0 || snd_midi_event_new(512, &encoder_) < 0) {
        return false;
    }
    // Full messages only, so that events of several senders can be mixed.
    snd_midi_event_no_status(decoder_, 1);
    return true;
}

std::vector<uint8_t> AlsaMidi::receive() {
    std::vector<uint8_t> bytes;
    snd_seq_event_t* event;
    while (port_ >= 0 && snd_seq_event_input(seq_, &event) >= 0) {
        uint8_t buffer[512];
        const long size = snd_midi_event_decode(decoder_, buffer, sizeof(buffer), event);
        if (size > 0) {
            bytes.insert(bytes.end(), buffer, buffer + size);
        }
    }
    return bytes;
}

void AlsaMidi::send(const std::vector<uint8_t>& bytes) {
    if (port_ < 0) {
        return;
    }
    for (uint8_t byte : bytes) {
        snd_seq_event_t event;
        snd_seq_ev_clear(&event);
        if (snd_midi_event_encode_byte(encoder_, byte, &event) == 1) {
            snd_seq_ev_set_source(&event, port_);
            snd_seq_ev_set_subs(&event);
            snd_seq_ev_set_direct(&event);
            snd_seq_event_output_direct(seq_, &event);
        }
    }
}
