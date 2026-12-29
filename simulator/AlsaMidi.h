#ifndef ALSA_MIDI_H_
#define ALSA_MIDI_H_

#include <cstdint>
#include <vector>

typedef struct _snd_seq snd_seq_t;
typedef struct snd_midi_event snd_midi_event_t;

// The ALSA port "preenFM3 simulator": connect a keyboard or a DAW to it.
class AlsaMidi {
public:
    AlsaMidi();
    ~AlsaMidi();
    // False when ALSA is not available: the simulator works without it.
    bool open();
    // Bytes received since the last call.
    std::vector<uint8_t> receive();
    void send(const std::vector<uint8_t>& bytes);

private:
    snd_seq_t* seq_;
    snd_midi_event_t* decoder_;
    snd_midi_event_t* encoder_;
    int port_;
};

#endif
