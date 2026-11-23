// SPDX-License-Identifier: MIT
#include "picoapi.h"
#include "provider_io.h"
#include <algorithm>
#include <cstdlib>
#include <stdexcept>
#include <string>
#include <vector>

struct Voice { const char *id, *name, *signal; };
static const Voice voices[] = {
    {"en-US", "English (United States)", "en-US_lh0_sg.bin"},
    {"en-GB", "English (United Kingdom)", "en-GB_kh0_sg.bin"},
    {"de-DE", "German", "de-DE_gl0_sg.bin"},
    {"es-ES", "Spanish", "es-ES_zl0_sg.bin"},
    {"fr-FR", "French", "fr-FR_nk0_sg.bin"},
    {"it-IT", "Italian", "it-IT_cm0_sg.bin"}
};

static bool read_text(std::string &text) {
    unsigned char raw[4097];
    size_t size = fread(raw, 1, sizeof raw, stdin);
    if (ferror(stdin) || size > 4096) return false;
    for (size_t i = 0; i < size;) {
        size_t start = i;
        unsigned char first = raw[i++];
        uint32_t point;
        unsigned count;
        if (first < 128) { point = first; count = 0; }
        else if (first >= 0xc2 && first <= 0xdf) { point = first & 31U; count = 1; }
        else if (first >= 0xe0 && first <= 0xef) { point = first & 15U; count = 2; }
        else if (first >= 0xf0 && first <= 0xf4) { point = first & 7U; count = 3; }
        else return false;
        for (unsigned n = 0; n < count; ++n) {
            if (i == size || (raw[i] & 0xc0) != 0x80) return false;
            point = (point << 6) | (raw[i++] & 63U);
        }
        if (!point || (count == 1 && point < 128) || (count == 2 && point < 2048) ||
            (count == 3 && point < 65536) || (point >= 0xd800 && point <= 0xdfff) || point > 0x10ffff)
            return false;
        // Plain text cannot introduce Pico's speed, file-play or file-write tags.
        if (point < 32 || point == 127 || point == '<' || point == '>') text += ' ';
        else text.append(reinterpret_cast<const char *>(raw + start), i - start);
    }
    return true;
}

struct Engine {
    std::vector<unsigned char> memory = std::vector<unsigned char>(2500000);
    pico_System system{};
    pico_Engine engine{};
    ~Engine() {
        if (engine) pico_disposeEngine(system, &engine);
        if (system) pico_terminate(&system);
    }
    void check(pico_Status status, const std::string &operation) {
        if (status == PICO_OK) return;
        pico_Retstring message{};
        if (system) pico_getSystemStatusMessage(system, status, message);
        throw std::runtime_error(operation + " (" + std::to_string(status) + "): " + message);
    }
    void load(const std::string &path) {
        pico_Resource resource{};
        pico_Char name[PICO_MAX_RESOURCE_NAME_SIZE]{};
        check(pico_loadResource(system, reinterpret_cast<const pico_Char *>(path.c_str()), &resource), "cannot load " + path);
        check(pico_getResourceName(system, resource, reinterpret_cast<char *>(name)), "resource name");
        check(pico_addResourceToVoiceDefinition(system, reinterpret_cast<const pico_Char *>("BreadPico"), name), "voice resource");
    }
};

static int run(int argc, char **argv) {
    if (argc == 2 && !strcmp(argv[1], "voices")) {
        for (const auto &voice : voices) printf("%s\t%s\n", voice.id, voice.name);
        return 0;
    }
    int rate;
    if (argc != 4 || strcmp(argv[1], "synthesize") || provider_rate(argv[3], &rate) < 0) return 2;
    const Voice *voice = nullptr;
    for (const auto &candidate : voices) if (!strcmp(argv[2], candidate.id)) voice = &candidate;
    if (!voice) return 2;
    std::string text;
    if (!read_text(text)) { fputs("pico: invalid or oversized UTF-8 input\n", stderr); return 2; }
    const char *override = getenv("NLS_PICO_DATA");
    const char *root = getenv("NLS_AUDIO_ROOT");
    std::string data = override && *override ? override : std::string(root ? root : "") + "/opt/share/tts-pico/lang";
    Engine pico;
    pico.check(pico_initialize(pico.memory.data(), pico.memory.size(), &pico.system), "initialize");
    pico.check(pico_createVoiceDefinition(pico.system, reinterpret_cast<const pico_Char *>("BreadPico")), "create voice");
    pico.load(data + "/" + voice->id + "_ta.bin");
    pico.load(data + "/" + voice->signal);
    pico.check(pico_newEngine(pico.system, reinterpret_cast<const pico_Char *>("BreadPico"), &pico.engine), "create engine");
    // Pico's native speed is a percentage of its normal speaking rate.
    std::string input = "<speed level='" + std::to_string((rate * 100 + 87) / 175) + "'>" + text + "</speed>";
    input += '\0';
    size_t offset = 0;
    std::vector<int16_t> pcm;
    unsigned calls = 0;
    while (offset < input.size()) {
        pico_Int16 sent{};
        pico.check(pico_putTextUtf8(pico.engine, reinterpret_cast<const pico_Char *>(input.data() + offset),
                                  static_cast<pico_Int16>(input.size() - offset), &sent), "feed text");
        if (sent < 0 || static_cast<size_t>(sent) > input.size() - offset) throw std::runtime_error("invalid text consumption");
        offset += sent;
        size_t previous = pcm.size();
        pico_Status status;
        do {
            int16_t buffer[2048];
            pico_Int16 bytes{}, type{};
            status = pico_getData(pico.engine, buffer, sizeof buffer, &bytes, &type);
            if (status != PICO_STEP_BUSY && status != PICO_STEP_IDLE) {
                pico.check(status, "synthesis");
                throw std::runtime_error("unexpected synthesis status");
            }
            if (bytes < 0 || static_cast<size_t>(bytes) > sizeof buffer || bytes % 2 || (bytes && type != PICO_DATA_PCM_16BIT))
                throw std::runtime_error("invalid PCM from engine");
            if (pcm.size() + bytes / 2 > 16000U * 600 || ++calls > 2000000) throw std::runtime_error("synthesis limit exceeded");
            pcm.insert(pcm.end(), buffer, buffer + bytes / 2);
        } while (status == PICO_STEP_BUSY);
        if (!sent && pcm.size() == previous) throw std::runtime_error("engine made no progress");
    }
    return provider_wav(pcm.data(), pcm.size(), 16000) < 0 ? 1 : 0;
}

int main(int argc, char **argv) {
    try { return run(argc, argv); }
    catch (const std::exception &error) { fprintf(stderr, "pico: %s\n", error.what()); return 1; }
}
