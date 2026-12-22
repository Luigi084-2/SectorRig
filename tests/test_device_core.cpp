// SPDX-License-Identifier: GPL-3.0-or-later
// Tests of the MiniLab layer that needs neither Qt nor a device: port names, identity replies, display text.
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "device/DeviceState.h"
#include "device/Identity.h"
#include "device/MidiPorts.h"
#include "device/OledText.h"

using namespace rt::device;

static int g_failures = 0;
static int g_checks = 0;
#define CHECK(cond)                                                                    \
    do {                                                                               \
        ++g_checks;                                                                    \
        if (!(cond)) {                                                                 \
            ++g_failures;                                                              \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);                \
        }                                                                              \
    } while (0)
#define CHECK_EQ(a, b)                                                                 \
    do {                                                                               \
        ++g_checks;                                                                    \
        const auto va = (a);                                                           \
        const auto vb = (b);                                                           \
        if (!(va == vb)) {                                                             \
            ++g_failures;                                                              \
            std::printf("FAIL %s:%d: %s == %s\n", __FILE__, __LINE__, #a, #b);         \
        }                                                                              \
    } while (0)

static int roles(const char* name) { return identifyPort(name).roles; }
static const int kMain = CS_ROLE_KEYS | CS_ROLE_CONTROLS | CS_ROLE_DISPLAY;

static void portNames() {
    // ALSA through RtMidi: client:port client-id:port-id, with or without jack names.
    CHECK_EQ(roles("Minilab3:Minilab3 MIDI 24:0"), kMain);
    CHECK_EQ(roles("Minilab3:Minilab3 Minilab3 MIDI 24:0"), kMain);
    CHECK_EQ(roles("Minilab3:Minilab3 DIN THRU 24:1"), 0);
    CHECK_EQ(roles("Minilab3:Minilab3 Minilab3 MCU/HUI 24:2"), 0);
    CHECK_EQ(roles("Minilab3:Minilab3 ALV 24:3"), 0);
    CHECK_EQ(roles("Minilab3:Minilab3 MIDI 1 24:0"), kMain);
    CHECK_EQ(roles("Minilab3:Minilab3 MIDI 2 24:1"), 0);
    CHECK_EQ(roles("Minilab3:Minilab3 MIDI 4 24:3"), 0);
    // macOS
    CHECK_EQ(roles("Minilab3 MIDI"), kMain);
    CHECK_EQ(roles("Minilab3 Minilab3 MIDI"), kMain);
    CHECK_EQ(roles("Minilab3 ALV"), 0);
    // Windows
    CHECK_EQ(roles("Minilab3"), kMain);
    CHECK_EQ(roles("MiniLab 3"), kMain);
    CHECK_EQ(roles("MIDIIN2 (Minilab3)"), 0);
    CHECK_EQ(roles("MIDIOUT3 (Minilab3)"), 0);
    // Not a supported device.
    CHECK(identifyPort("Midi Through:Midi Through Port-0 14:0").model == nullptr);
    CHECK(identifyPort("Launchkey Mini MK3 MIDI").model == nullptr);
    CHECK(identifyPort("").model == nullptr);
    // The model found is the MiniLab 3.
    const PortMatch m = identifyPort("Minilab3:Minilab3 MIDI 24:0");
    CHECK(m.model != nullptr && std::strcmp(m.model->name, "MiniLab 3") == 0);
}

static void choosingPorts() {
    // Linux: the four ports of the MiniLab after the system's own ports.
    const std::vector<std::string> ins = {"Midi Through:Midi Through Port-0 14:0", "Minilab3:Minilab3 MIDI 24:0",
                                          "Minilab3:Minilab3 DIN THRU 24:1", "Minilab3:Minilab3 MCU/HUI 24:2",
                                          "Minilab3:Minilab3 ALV 24:3"};
    const std::vector<std::string> outs = {"Midi Through:Midi Through Port-0 14:0", "Minilab3:Minilab3 MIDI 24:0",
                                           "Minilab3:Minilab3 DIN THRU 24:1", "Minilab3:Minilab3 MCU/HUI 24:2",
                                           "Minilab3:Minilab3 ALV 24:3"};
    DevicePorts d = chooseDevicePorts(ins, outs);
    CHECK(d.found());
    CHECK(d.canDisplay());
    CHECK_EQ(d.input, 1);
    CHECK_EQ(d.output, 1);

    // Windows: main port + extra ports, other devices first.
    d = chooseDevicePorts({"Microsoft GS Wavetable Synth", "Minilab3", "MIDIIN2 (Minilab3)", "MIDIIN3 (Minilab3)"},
                          {"Microsoft GS Wavetable Synth", "MIDIOUT2 (Minilab3)", "Minilab3"});
    CHECK_EQ(d.input, 1);
    CHECK_EQ(d.output, 2);

    // No device.
    d = chooseDevicePorts({"Midi Through:Midi Through Port-0 14:0"}, {"Midi Through:Midi Through Port-0 14:0"});
    CHECK(!d.found());
    CHECK(!d.canDisplay());

    // Input present, no output (driver problem): found, but nothing can be displayed.
    d = chooseDevicePorts({"Minilab3 MIDI"}, {});
    CHECK(d.found());
    CHECK(!d.canDisplay());
}

static void keyLab() {
    // The KeyLab Essential 49 mk3 as each system names its ports (labsupport's names; the Windows and Linux
    // spellings follow the MiniLab's, to be confirmed on the device).
    for (const char* name : {"KL Essential 49 mk3:KL Essential 49 mk3 MIDI 28:0", "KL Essential 49 mk3 MIDI", "KL Essential 49 mk3"}) {
        const PortMatch m = identifyPort(name);
        CHECK(m.model != nullptr && std::strcmp(m.model->name, "KeyLab Essential 49 mk3") == 0);
        CHECK(m.model != nullptr && m.model->family == CS_FAMILY_KEYLAB_ESSENTIAL_MK3);
    }
    // Its extra ports are not taken for the controls.
    DevicePorts d = chooseDevicePorts({"KL Essential 49 mk3:KL Essential 49 mk3 DINTHRU 28:1", "KL Essential 49 mk3:KL Essential 49 mk3 MIDI 28:0",
                                       "KL Essential 49 mk3:KL Essential 49 mk3 MCU/HUI 28:2", "KL Essential 49 mk3:KL Essential 49 mk3 ALV 28:3"},
                                      {"KL Essential 49 mk3:KL Essential 49 mk3 MIDI 28:0"});
    CHECK(d.found() && d.input == 1 && d.output == 0);
    d = chooseDevicePorts({"KL Essential 49 mk3", "MIDIIN2 (KL Essential 49 mk3)", "MIDIIN3 (KL Essential 49 mk3)"},
                          {"MIDIOUT2 (KL Essential 49 mk3)", "KL Essential 49 mk3"});
    CHECK(d.found() && d.input == 0 && d.output == 1);

    // Both keyboards plugged in: automatic takes the MiniLab 3, a preference the KeyLab, and a preference for a
    // keyboard that is not there the other one.
    const std::vector<std::string> ins = {"KL Essential 49 mk3:KL Essential 49 mk3 MIDI 28:0", "Minilab3:Minilab3 MIDI 24:0"};
    const std::vector<std::string> outs = ins;
    d = chooseDevicePorts(ins, outs);
    CHECK(d.found() && d.model->family == CS_FAMILY_MINILAB3 && d.input == 1 && d.output == 1);
    d = chooseDevicePorts(ins, outs, CS_FAMILY_KEYLAB_ESSENTIAL_MK3);
    CHECK(d.found() && d.model->family == CS_FAMILY_KEYLAB_ESSENTIAL_MK3 && d.input == 0 && d.output == 0);
    d = chooseDevicePorts({"KL Essential 49 mk3 MIDI"}, {"KL Essential 49 mk3 MIDI"}, CS_FAMILY_MINILAB3);
    CHECK(d.found() && d.model->family == CS_FAMILY_KEYLAB_ESSENTIAL_MK3);
    const auto present = modelsPresent({"Midi Through:Midi Through Port-0 14:0", "Minilab3:Minilab3 MIDI 24:0", "Minilab3:Minilab3 ALV 24:3",
                                        "KL Essential 49 mk3 MIDI"});
    CHECK_EQ(present.size(), size_t(2));
    CHECK(present.size() == 2 && std::strcmp(present[0]->name, "MiniLab 3") == 0 && std::strcmp(present[1]->name, "KeyLab Essential 49 mk3") == 0);
    // The Essential carries its keys and controls on one port: no keys port of its own.
    d = chooseDevicePorts({"KL Essential 49 mk3:KL Essential 49 mk3 MIDI 28:0"}, {"KL Essential 49 mk3:KL Essential 49 mk3 MIDI 28:0"});
    CHECK(d.found() && d.keysInput == -1);

    // KeyLab mk3: the controls on "DAW", the keys on "MIDI" (both opened), the display on "DAW".
    d = chooseDevicePorts({"KeyLab 61 mk3:KeyLab 61 mk3 MIDI 28:0", "KeyLab 61 mk3:KeyLab 61 mk3 DAW 28:1"},
                          {"KeyLab 61 mk3:KeyLab 61 mk3 MIDI 28:0", "KeyLab 61 mk3:KeyLab 61 mk3 DAW 28:1"});
    CHECK(d.found() && d.model->family == CS_FAMILY_KEYLAB_MK3);
    CHECK_EQ(d.input, 1);
    CHECK_EQ(d.keysInput, 0);
    CHECK_EQ(d.output, 1);
    d = chooseDevicePorts({"KeyLab 88 mk3 MIDI", "KeyLab 88 mk3 DAW"}, {"KeyLab 88 mk3 MIDI", "KeyLab 88 mk3 DAW"}, CS_FAMILY_KEYLAB_MK3);
    CHECK(d.found() && d.input == 1 && d.keysInput == 0 && d.output == 1);
    // The MiniLab 3 still first in automatic, the KeyLab mk3 on request.
    const std::vector<std::string> three = {"KeyLab 61 mk3 MIDI", "KeyLab 61 mk3 DAW", "Minilab3 MIDI", "KL Essential 49 mk3 MIDI"};
    CHECK(chooseDevicePorts(three, three).model->family == CS_FAMILY_MINILAB3);
    CHECK(chooseDevicePorts(three, three, CS_FAMILY_KEYLAB_MK3).model->family == CS_FAMILY_KEYLAB_MK3);
    CHECK(chooseDevicePorts(three, three, CS_FAMILY_KEYLAB_ESSENTIAL_MK3).model->family == CS_FAMILY_KEYLAB_ESSENTIAL_MK3);
    CHECK_EQ(modelsPresent(three).size(), size_t(3));

    // The keys of each model, from its name.
    int sizes[6] = {0, 0, 0, 0, 0, 0};
    for (const cs_model* m = cs_models; m->name; ++m) {
        const int k = keyCountOf(m);
        if (m->family == CS_FAMILY_MINILAB3) CHECK_EQ(k, 25);
        if (std::strstr(m->name, " 49 ")) CHECK_EQ(k, 49);
        if (std::strstr(m->name, " 61")) CHECK_EQ(k, 61);
        if (std::strstr(m->name, " 88")) CHECK_EQ(k, 88);
        if (m->family == CS_FAMILY_MINILAB37) CHECK_EQ(k, 37);
        sizes[k == 25 ? 0 : k == 49 ? 1 : k == 61 ? 2 : k == 88 ? 3 : k == 37 ? 4 : 5]++;
    }
    CHECK_EQ(sizes[4], 1);
    CHECK_EQ(sizes[5], 0);
    CHECK_EQ(keyCountOf(nullptr), 25);

    // MiniLab 37: Windows and macOS names (Arturia's support pages and its Logic script); the controls on
    // "DAW", the keys on "MIDI"; never taken for a MiniLab 3, nor a MiniLab 3 for it.
    d = chooseDevicePorts({"MiniLab 37 MIDI", "MiniLab 37 DAW"}, {"MiniLab 37 MIDI", "MiniLab 37 DAW"});
    CHECK(d.found() && d.model->family == CS_FAMILY_MINILAB37);
    CHECK(d.input == 1 && d.keysInput == 0 && d.output == 1);
    d = chooseDevicePorts({"Minilab37 MIDI", "Minilab37 DAW"}, {"Minilab37 MIDI", "Minilab37 DAW"});
    CHECK(d.found() && d.model->family == CS_FAMILY_MINILAB37 && d.input == 1 && d.keysInput == 0);
    CHECK(identifyPort("Minilab3 MIDI").model && identifyPort("Minilab3 MIDI").model->family == CS_FAMILY_MINILAB3);
    CHECK(identifyPort("MiniLab 37 DAW").model && identifyPort("MiniLab 37 DAW").model->family == CS_FAMILY_MINILAB37);
    const std::vector<std::string> both = {"Minilab37 MIDI", "Minilab37 DAW", "Minilab3 MIDI"};
    d = chooseDevicePorts(both, both);
    CHECK(d.found() && d.model->family == CS_FAMILY_MINILAB3 && d.input == 2);
    d = chooseDevicePorts(both, both, CS_FAMILY_MINILAB37);
    CHECK(d.found() && d.model->family == CS_FAMILY_MINILAB37 && d.input == 1 && d.keysInput == 0);
}

static void identity() {
    const std::vector<uint8_t> req = identityRequest();
    CHECK_EQ(toHex(req.data(), req.size()), std::string("F0 7E 7F 06 01 F7"));

    // Arturia (3-byte manufacturer 00 20 6B), family 02 00, model 04 01, version 1 2 3 4.
    const uint8_t reply[] = {0xF0, 0x7E, 0x7F, 0x06, 0x02, 0x00, 0x20, 0x6B, 0x02, 0x00, 0x04, 0x01, 0x01, 0x02, 0x03, 0x04, 0xF7};
    DeviceIdentity id = parseIdentityReply(reply, sizeof reply);
    CHECK(id.valid);
    CHECK(id.isArturia());
    CHECK_EQ(id.manufacturerHex(), std::string("00 20 6B"));
    CHECK_EQ(id.family, 2);
    CHECK_EQ(id.model, 4 | (1 << 7));
    CHECK_EQ(id.versionString(), std::string("4.3.2.1"));   // least significant byte first
    CHECK_EQ(id.deviceId, 0x7F);

    // One-byte manufacturer (0x41).
    const uint8_t one[] = {0xF0, 0x7E, 0x10, 0x06, 0x02, 0x41, 0x01, 0x00, 0x02, 0x00, 0x00, 0x00, 0x01, 0x00, 0xF7};
    id = parseIdentityReply(one, sizeof one);
    CHECK(id.valid);
    CHECK(!id.isArturia());
    CHECK_EQ(id.deviceId, 0x10);

    // Not an identity reply / truncated / wrong length / 8-bit data byte.
    const uint8_t request[] = {0xF0, 0x7E, 0x7F, 0x06, 0x01, 0xF7};
    CHECK(!parseIdentityReply(request, sizeof request).valid);
    CHECK(!parseIdentityReply(reply, sizeof reply - 1).valid);
    uint8_t longer[sizeof reply + 1];
    std::memcpy(longer, reply, sizeof reply - 1);
    longer[sizeof reply - 1] = 0x00;
    longer[sizeof reply] = 0xF7;
    CHECK(!parseIdentityReply(longer, sizeof longer).valid);
    uint8_t bad[sizeof reply];
    std::memcpy(bad, reply, sizeof reply);
    bad[12] = 0x81;
    CHECK(!parseIdentityReply(bad, sizeof bad).valid);
    CHECK(!parseIdentityReply(nullptr, 0).valid);
}

static std::string oled(const char* s) { return toOledAscii(s); }

static void displayText() {
    CHECK_EQ(oled("SectorRig"), std::string("SectorRig"));
    CHECK_EQ(oled("Réglages généraux"), std::string("Reglages generaux"));
    CHECK_EQ(oled("Größe Straße"), std::string("Grosse Strasse"));
    CHECK_EQ(oled("Ação São Paulo"), std::string("Acao Sao Paulo"));
    CHECK_EQ(oled("Œuvre Æ ø Ł"), std::string("OEuvre AE o L"));
    CHECK_EQ(oled("Привет, мир"), std::string("Privet, mir"));
    CHECK_EQ(oled("Щука ЁЖ"), std::string("Shchuka YoZh"));
    CHECK_EQ(oled("« Ça va… » — oui"), std::string("\" Ca va... \" - oui"));
    CHECK_EQ(oled("Do\xe2\x99\xaf / Si\xe2\x99\xad"), std::string("Do# / Sib"));          // ♯ ♭
    CHECK_EQ(oled("\xef\xbc\xa1\xef\xbc\x91"), std::string("A1"));                       // full-width Ａ１
    CHECK_EQ(oled("Tab\there"), std::string("Tab here"));
    int missing = -1;
    CHECK_EQ(toOledAscii("钢琴 Piano", &missing), std::string("?? Piano"));
    CHECK_EQ(missing, 2);
    CHECK(!readsOnOled("设置"));
    CHECK(!readsOnOled("ピアノ"));
    CHECK(readsOnOled("Настройки"));
    CHECK(readsOnOled("Configuración"));
    // Invalid UTF-8: one '?' per bad byte, never a crash.
    CHECK_EQ(toOledAscii("a\xff" "b\xc3", &missing), std::string("a?b?"));
    CHECK_EQ(missing, 2);
    CHECK_EQ(oled("\xe0\x80\x80"), std::string("???"));   // overlong
    // Every Latin-1 and Latin Extended-A letter has a form.
    for (unsigned c = 0xA0; c <= 0x17F; ++c) {
        std::string s;
        s += static_cast<char>(0xC0 | (c >> 6));
        s += static_cast<char>(0x80 | (c & 0x3F));
        CHECK(readsOnOled(s));
    }
    for (unsigned c = 0x410; c <= 0x44F; ++c) {
        std::string s;
        s += static_cast<char>(0xC0 | (c >> 6));
        s += static_cast<char>(0x80 | (c & 0x3F));
        CHECK(readsOnOled(s));
    }
}

// Program and pad bank, as sent by a MiniLab 3 (firmware 1.1.1.78) when they change on the device.
static void deviceState() {
    const uint8_t bankB[] = {0xF0, 0x00, 0x20, 0x6B, 0x7F, 0x42, 0x02, 0x00, 0x40, 0x63, 0x01, 0xF7};
    DeviceState s = parseDeviceState(bankB, sizeof bankB);
    CHECK(s.kind == DeviceState::PadBank);
    CHECK_EQ(s.value, 1);
    const uint8_t user[] = {0xF0, 0x00, 0x20, 0x6B, 0x7F, 0x42, 0x02, 0x00, 0x40, 0x62, 0x01, 0xF7};
    s = parseDeviceState(user, sizeof user);
    CHECK(s.kind == DeviceState::Program);
    CHECK(s.program() == DeviceProgram::User);
    const uint8_t daw[] = {0xF0, 0x00, 0x20, 0x6B, 0x7F, 0x42, 0x02, 0x00, 0x40, 0x62, 0x02, 0xF7};
    CHECK(parseDeviceState(daw, sizeof daw).program() == DeviceProgram::Daw);
    // Anything else is not a state message.
    const uint8_t other[] = {0xF0, 0x00, 0x20, 0x6B, 0x7F, 0x42, 0x02, 0x00, 0x40, 0x64, 0x01, 0xF7};
    CHECK(parseDeviceState(other, sizeof other).kind == DeviceState::None);
    CHECK(parseDeviceState(bankB, sizeof bankB - 1).kind == DeviceState::None);
    CHECK(parseDeviceState(nullptr, 0).kind == DeviceState::None);
    CHECK(isUserProgramControl(0xB0, 9));
    CHECK(!isUserProgramControl(0xB0, 27));
    CHECK(!isUserProgramControl(0xB1, 9));
}

int main() {
    portNames();
    deviceState();
    choosingPorts();
    keyLab();
    identity();
    displayText();
    std::printf("%d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
