// SPDX-License-Identifier: GPL-3.0-or-later
#include "MiniLabDevice.h"

#include <QMetaObject>
#include <QStringList>
#include <QTimer>
#include <algorithm>

#include "RtMidi.h"
#include "device/OledText.h"

namespace rt::device {
namespace {

constexpr int kScanMs = 1500;
constexpr int kRefreshMs = 10000;     // display written again after this long without activity
constexpr const char* kClientName = "SectorRig";

QString noteName(int n) {
    static const char* names[12] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
    return QStringLiteral("%1%2").arg(QLatin1String(names[n % 12])).arg(n / 12 - 1);   // 60 = C4
}

QString buttonName(int b) {
    switch (b) {
    case CS_BTN_PLAY: return QStringLiteral("Play");
    case CS_BTN_STOP: return QStringLiteral("Stop");
    case CS_BTN_RECORD: return QStringLiteral("Record");
    case CS_BTN_LOOP: return QStringLiteral("Loop");
    case CS_BTN_TAP: return QStringLiteral("Tap tempo");
    case CS_BTN_REWIND: return QStringLiteral("Rewind");
    case CS_BTN_FORWARD: return QStringLiteral("Forward");
    default: return QStringLiteral("Button %1").arg(b);
    }
}

void errorCallback(RtMidiError::Type type, const std::string& text, void* user) {
    // Warnings (a port that vanished while being listed...) are part of normal life: only errors are reported.
    if (type == RtMidiError::WARNING || type == RtMidiError::DEBUG_WARNING) return;
    auto* self = static_cast<MiniLabDevice*>(user);
    const QString message = QString::fromStdString(text);
    QMetaObject::invokeMethod(self, [self, message] { emit self->problem(message); }, Qt::QueuedConnection);
}

QStringList portNames(RtMidi* m) {
    QStringList out;
    if (!m) return out;
    const unsigned n = m->getPortCount();
    for (unsigned i = 0; i < n; ++i) out << QString::fromStdString(m->getPortName(i));
    return out;
}

std::vector<std::string> toStd(const QStringList& l) {
    std::vector<std::string> v;
    v.reserve(l.size());
    for (const QString& s : l) v.push_back(s.toStdString());
    return v;
}

} // namespace

MiniLabDevice::MiniLabDevice(QObject* parent) : QObject(parent), m_pads(16) {
    m_clock.start();
    m_lastActivity.start();
    m_scanTimer.setInterval(kScanMs);
    connect(&m_scanTimer, &QTimer::timeout, this, &MiniLabDevice::scan);
    m_refresh.setInterval(1000);
    connect(&m_refresh, &QTimer::timeout, this, [this] {
        // The firmware may draw its own screen (a knob touched, a program change): ours is written again
        // after a pause, never while the user is playing with the controls.
        if (!m_out || m_wrongMode || m_lastActivity.elapsed() < kRefreshMs) return;
        m_lastActivity.restart();
        if (!m_line1.isEmpty() || !m_line2.isEmpty()) showText(m_line1, m_line2);
    });
}

MiniLabDevice::~MiniLabDevice() { close(false); }

QStringList MiniLabDevice::compiledBackends() {
    std::vector<RtMidi::Api> apis;
    RtMidi::getCompiledApi(apis);
    QStringList out;
    for (RtMidi::Api a : apis) out << QString::fromStdString(RtMidi::getApiDisplayName(a));
    return out;
}

QString MiniLabDevice::modelName() const { return m_model ? QString::fromUtf8(m_model->name) : QString(); }

QString MiniLabDevice::modeHint() const {
    const char* h = m_model ? cs_mode_hint(m_model) : nullptr;
    return h ? QString::fromUtf8(h) : QString();
}

void MiniLabDevice::start() {
    scan();
    m_scanTimer.start();
    m_refresh.start();
}

void MiniLabDevice::rescan() {
    close(true);
    scan();
}

void MiniLabDevice::setPreferredFamily(int family) {
    if (family == m_preferredFamily) return;
    m_preferredFamily = family;
    if (isConnected()) rescan();   // the preferred one opened, if it is plugged in (else the same again)
}

void MiniLabDevice::scan() {
    try {
        if (!m_probeIn) {
            m_probeIn = std::make_unique<RtMidiIn>(RtMidi::UNSPECIFIED, std::string(kClientName) + " (scan)");
            m_probeIn->setErrorCallback(&errorCallback, this);
        }
        if (!m_probeOut) {
            m_probeOut = std::make_unique<RtMidiOut>(RtMidi::UNSPECIFIED, std::string(kClientName) + " (scan)");
            m_probeOut->setErrorCallback(&errorCallback, this);
        }
    } catch (const RtMidiError& e) {
        const QString msg = QString::fromStdString(e.getMessage());
        if (msg != m_lastProblem) {
            m_lastProblem = msg;
            emit problem(msg);
        }
        return;
    }
    const QStringList ins = portNames(m_probeIn.get());
    const QStringList outs = portNames(m_probeOut.get());
    m_systemIns = ins;
    m_systemOuts = outs;
    m_present.clear();
    for (const cs_model* m : modelsPresent(toStd(ins))) m_present << QString::fromUtf8(m->name);
    const DevicePorts found = chooseDevicePorts(toStd(ins), toStd(outs), m_preferredFamily);
    if (m_in) {
        // Still there (by name: numbers change when other devices come and go)?
        const bool inStill = ins.contains(QString::fromStdString(m_ports.inputName));
        const bool outStill = m_ports.outputName.empty() || outs.contains(QString::fromStdString(m_ports.outputName));
        if (inStill && outStill) return;
        close(true);
    }
    if (found.found()) open(found);
}

void MiniLabDevice::open(const DevicePorts& ports) {
    try {
        auto in = std::make_unique<RtMidiIn>(RtMidi::UNSPECIFIED, kClientName, 1000);
        in->setErrorCallback(&errorCallback, this);
        in->openPort(static_cast<unsigned>(ports.input), std::string(kClientName) + " in");
        if (!in->isPortOpen()) return;
        in->ignoreTypes(false, true, true);   // SysEx wanted (identity); clock and active sensing ignored
        in->setCallback(&MiniLabDevice::onMidi, this);
        std::unique_ptr<RtMidiIn> keys;
        if (ports.keysInput >= 0) {   // the keys' own port (KeyLab mk3)
            keys = std::make_unique<RtMidiIn>(RtMidi::UNSPECIFIED, kClientName, 1000);
            keys->setErrorCallback(&errorCallback, this);
            keys->openPort(static_cast<unsigned>(ports.keysInput), std::string(kClientName) + " keys");
            if (keys->isPortOpen()) {
                keys->ignoreTypes(false, true, true);
                keys->setCallback(&MiniLabDevice::onKeysMidi, this);
            } else {
                keys.reset();
            }
        }
        std::unique_ptr<RtMidiOut> out;
        if (ports.output >= 0) {
            out = std::make_unique<RtMidiOut>(RtMidi::UNSPECIFIED, kClientName);
            out->setErrorCallback(&errorCallback, this);
            out->openPort(static_cast<unsigned>(ports.output), std::string(kClientName) + " out");
            if (!out->isPortOpen()) out.reset();
        }
        m_in = std::move(in);
        m_keysIn = std::move(keys);
        m_out = std::move(out);
    } catch (const RtMidiError& e) {
        emit problem(QString::fromStdString(e.getMessage()));
        m_in.reset();
        m_keysIn.reset();
        m_out.reset();
        return;
    }
    m_ports = ports;
    m_model = ports.model;
    cs_decoder_init(&m_decoder, m_model);
    m_identity = DeviceIdentity{};
    m_wrongMode = false;
    m_padBank = -1;
    emit connectedChanged(true);
    requestIdentity();
    takeDisplay();
    if (m_listenAll) openExtraPorts();
}

void MiniLabDevice::setListenAll(bool on) {
    m_listenAll = on;
    if (on && isConnected()) openExtraPorts();
    else closeExtraPorts();
}

void MiniLabDevice::openExtraPorts() {
    closeExtraPorts();
    if (!m_model) return;
    for (int i = 0; i < m_systemIns.size(); ++i) {
        const std::string name = m_systemIns[i].toStdString();
        if (name == m_ports.inputName || name == m_ports.keysInputName || identifyPort(name).model != m_model) continue;
        try {
            auto port = std::make_unique<ExtraPort>();
            port->self = this;
            port->name = m_systemIns[i];
            port->in = std::make_unique<RtMidiIn>(RtMidi::UNSPECIFIED, kClientName, 1000);
            port->in->setErrorCallback(&errorCallback, this);
            port->in->openPort(static_cast<unsigned>(i), std::string(kClientName) + " listen");
            if (!port->in->isPortOpen()) continue;
            port->in->ignoreTypes(false, true, true);
            port->in->setCallback(&MiniLabDevice::onExtraMidi, port.get());
            emit midiLogged(true, QByteArray(), QStringLiteral("Listening to \"%1\" too").arg(port->name));
            m_extra.push_back(std::move(port));
        } catch (const RtMidiError& e) {
            emit problem(QString::fromStdString(e.getMessage()));
        }
    }
}

void MiniLabDevice::closeExtraPorts() {
    for (auto& p : m_extra)
        if (p->in) p->in->cancelCallback();
    m_extra.clear();
}

void MiniLabDevice::onExtraMidi(double, std::vector<unsigned char>* message, void* user) {
    if (!message || message->empty()) return;
    auto* port = static_cast<ExtraPort*>(user);
    MiniLabDevice* self = port->self;
    const QByteArray bytes(reinterpret_cast<const char*>(message->data()), static_cast<int>(message->size()));
    const QString meaning = QStringLiteral("on \"%1\" (not used)").arg(port->name);
    QMetaObject::invokeMethod(self, [self, bytes, meaning] { emit self->midiLogged(true, bytes, meaning); }, Qt::QueuedConnection);
}

void MiniLabDevice::close(bool notify) {
    if (!m_in && !m_out) return;
    if (m_out && m_model) {
        uint8_t buf[CS_SYSEX_MAX];
        const size_t n = cs_disconnect(m_model, buf, sizeof buf);
        if (n) send(buf, n, QStringLiteral("Display given back to the device"));
    }
    closeExtraPorts();
    if (m_in) m_in->cancelCallback();
    m_in.reset();
    if (m_keysIn) m_keysIn->cancelCallback();
    m_keysIn.reset();
    m_out.reset();
    m_ports = DevicePorts{};
    m_model = nullptr;
    m_identity = DeviceIdentity{};
    const bool wasWrong = m_wrongMode;
    m_wrongMode = false;
    if (notify) {
        if (wasWrong) emit wrongModeChanged(false);
        emit connectedChanged(false);
    }
}

void MiniLabDevice::takeDisplay() {
    if (!m_out || !m_model) return;
    uint8_t buf[CS_SYSEX_MAX];
    const size_t n = cs_connect(m_model, buf, sizeof buf);
    if (n) send(buf, n, QStringLiteral("Display taken by SectorRig"));
    if (!m_line1.isEmpty() || !m_line2.isEmpty()) showText(m_line1, m_line2);
    for (int i = 0; i < static_cast<int>(m_pads.size()); ++i)
        if (m_pads[i].isValid()) setPadColor(i, m_pads[i]);
    for (int i = 0; i < 64; ++i)
        if (m_buttonLights[i].isValid()) setButtonLight(i, m_buttonLights[i]);
    sendSoftLabels();
}

int MiniLabDevice::softButtonCount() const { return m_model ? cs_soft_buttons(m_model) : 0; }

void MiniLabDevice::setSoftLabels(const QStringList& labels, unsigned active) {
    if (labels == m_softLabels && active == m_softActive) return;
    m_softLabels = labels;
    m_softActive = active;
    sendSoftLabels();
}

void MiniLabDevice::sendSoftLabels() {
    if (!m_out || !m_model || m_wrongMode || m_softLabels.isEmpty()) return;
    const int count = std::min<int>(cs_soft_buttons(m_model), static_cast<int>(m_softLabels.size()));
    if (count <= 0) return;
    std::vector<std::string> text;
    std::vector<const char*> ptr;
    for (int i = 0; i < count; ++i) text.push_back(toOledAscii(m_softLabels[i].toStdString()));
    for (const std::string& t : text) ptr.push_back(t.c_str());
    uint8_t buf[CS_SYSEX_MAX];
    const size_t n = cs_soft_labels(m_model, ptr.data(), count, m_softActive, buf, sizeof buf);
    if (n) send(buf, n, QStringLiteral("Button labels: %1").arg(m_softLabels.mid(0, count).join(QStringLiteral(" | "))));
}

void MiniLabDevice::setButtonLight(int csButton, const QColor& color) {
    if (csButton < 0 || csButton >= 64) return;
    m_buttonLights[csButton] = color;
    if (!m_out || !m_model || m_wrongMode) return;
    uint8_t buf[CS_SYSEX_MAX];
    const size_t n = cs_button_light(m_model, csButton, color.red() / 2, color.green() / 2, color.blue() / 2, buf, sizeof buf);
    if (n) send(buf, n, QStringLiteral("%1 light %2").arg(buttonName(csButton), color.name()));
}

void MiniLabDevice::requestIdentity() {
    const std::vector<uint8_t> req = identityRequest();
    send(req.data(), req.size(), QStringLiteral("Identity request"));
}

void MiniLabDevice::showText(const QString& line1, const QString& line2) {
    m_line1 = line1;
    m_line2 = line2;
    if (!m_out || !m_model || m_wrongMode) return;
    const std::string a = toOledAscii(line1.toStdString());
    const std::string b = toOledAscii(line2.toStdString());
    uint8_t buf[CS_SYSEX_MAX];
    const size_t n = cs_text(m_model, a.c_str(), b.c_str(), buf, sizeof buf);
    if (n) send(buf, n, QStringLiteral("Display: \"%1\" / \"%2\"").arg(QString::fromStdString(a), QString::fromStdString(b)));
    sendSoftLabels();
}

void MiniLabDevice::showValue(bool fader, int value, const QString& line1, const QString& line2) {
    if (!m_out || !m_model || m_wrongMode) return;
    const std::string a = toOledAscii(line1.toStdString());
    const std::string b = toOledAscii(line2.toStdString());
    uint8_t buf[CS_SYSEX_MAX];
    const size_t n = cs_value(m_model, fader ? CS_BAR_FADER : CS_BAR_KNOB, qBound(0, value, 127), a.c_str(), b.c_str(),
                              buf, sizeof buf);
    if (n) send(buf, n, QStringLiteral("Display: value %1 \"%2\" / \"%3\"").arg(value).arg(QString::fromStdString(a), QString::fromStdString(b)));
}

void MiniLabDevice::relightPads() {
    for (int i = 0; i < static_cast<int>(m_pads.size()); ++i)
        if (m_pads[i].isValid()) setPadColor(i, m_pads[i]);
}

void MiniLabDevice::setPadColor(int pad, const QColor& color) {
    if (pad < 0 || pad >= static_cast<int>(m_pads.size())) return;
    m_pads[pad] = color;
    if (!m_out || !m_model || m_wrongMode) return;
    uint8_t buf[CS_SYSEX_MAX];
    const size_t n = cs_pad_light(m_model, pad, color.red() / 2, color.green() / 2, color.blue() / 2, buf, sizeof buf);
    if (n) send(buf, n, QStringLiteral("Pad %1 light %2").arg(pad + 1).arg(color.name()));
}

void MiniLabDevice::send(const uint8_t* data, size_t len, const QString& meaning) {
    if (!m_out || !data || !len) return;
    // A writer may return several SysEx messages in a row: each one is sent on its own.
    size_t start = 0;
    while (start < len) {
        size_t end = start + 1;
        if (data[start] == 0xF0) {
            while (end < len && data[end - 1] != 0xF7) ++end;
        } else {
            end = len;
        }
        try {
            m_out->sendMessage(data + start, end - start);
        } catch (const RtMidiError& e) {
            emit problem(QString::fromStdString(e.getMessage()));
            return;
        }
        emit midiLogged(false, QByteArray(reinterpret_cast<const char*>(data + start), static_cast<int>(end - start)), meaning);
        start = end;
    }
}

void MiniLabDevice::onMidi(double, std::vector<unsigned char>* message, void* user) {
    if (!message || message->empty()) return;
    auto* self = static_cast<MiniLabDevice*>(user);
    const QByteArray bytes(reinterpret_cast<const char*>(message->data()), static_cast<int>(message->size()));
    // Queued to the object's thread; dropped by Qt if the object is gone meanwhile.
    QMetaObject::invokeMethod(self, [self, bytes] { self->handle(bytes); }, Qt::QueuedConnection);
}

void MiniLabDevice::onKeysMidi(double, std::vector<unsigned char>* message, void* user) {
    if (!message || message->empty()) return;
    auto* self = static_cast<MiniLabDevice*>(user);
    const QByteArray bytes(reinterpret_cast<const char*>(message->data()), static_cast<int>(message->size()));
    QMetaObject::invokeMethod(self, [self, bytes] { self->handleKeys(bytes); }, Qt::QueuedConnection);
}

void MiniLabDevice::handleKeys(const QByteArray& msg) {
    // The keys' own port (KeyLab mk3, MiniLab 37): its notes, wheels, pressure and pedals are played. A
    // control that also comes on it (a pad or a knob, as some programs send them on both ports) is taken
    // from the controls port only, never twice.
    if (!m_in || msg.isEmpty() || !m_model) return;
    const auto* b = reinterpret_cast<const uint8_t*>(msg.constData());
    if (b[0] >= 0x80 && b[0] < 0xF0 && msg.size() >= 2) {
        const int status = b[0];
        const int d1 = b[1];
        const int d2 = msg.size() > 2 ? b[2] : 0;
        cs_decoder probe = m_decoder;
        const int kind = status >= 0xE0 ? CS_EV_NONE : cs_decode(&probe, status, d1, d2, m_clock.elapsed()).kind;
        const bool keyboard = (status & 0xF0) != 0xB0 || d1 == 1 || d1 == 2 || d1 == 4 || d1 == 7 || d1 == 11 || d1 == 64 || d1 == 66 || d1 == 67;
        if (kind != CS_EV_NONE || !keyboard) {
            emit midiLogged(true, msg, QStringLiteral("On the keys' port, left to the controls' port"));
            return;
        }
    }
    handle(msg);
}

void MiniLabDevice::setWrongMode(bool on) {
    if (on == m_wrongMode) return;
    m_wrongMode = on;
    emit wrongModeChanged(on);
    // Back in the DAW program: the device forgot the host, it is taken again.
    if (!on) takeDisplay();
}

void MiniLabDevice::handle(const QByteArray& msg) {
    if (!m_in || msg.isEmpty()) return;
    const auto* b = reinterpret_cast<const uint8_t*>(msg.constData());
    if (b[0] == 0xF0) {
        const DeviceIdentity id = parseIdentityReply(b, static_cast<size_t>(msg.size()));
        if (id.valid) {
            m_identity = id;
            emit midiLogged(true, msg, QStringLiteral("Identity: maker %1, family %2, model %3, version %4")
                                           .arg(QString::fromStdString(id.manufacturerHex()))
                                           .arg(id.family).arg(id.model)
                                           .arg(QString::fromStdString(id.versionString())));
            emit identityReceived();
            return;
        }
        // The state messages are the MiniLab 3's (measured on it); other devices are not read with them.
        const DeviceState st = family() == CS_FAMILY_MINILAB3 || family() == CS_FAMILY_MINILAB37 ? parseDeviceState(b, static_cast<size_t>(msg.size()))
                                                                                                  : DeviceState{};
        if (st.kind == DeviceState::PadBank) {
            emit midiLogged(true, msg, QStringLiteral("Pad bank %1").arg(st.value == 0 ? QStringLiteral("A") : QStringLiteral("B")));
            if (m_padBank != st.value) {
                m_padBank = st.value;
                emit padBankChanged(st.value);
            }
            return;
        }
        if (st.kind == DeviceState::Program) {
            const DeviceProgram p = st.program();
            emit midiLogged(true, msg, QStringLiteral("Program %1").arg(p == DeviceProgram::Daw ? QStringLiteral("DAW")
                                                                     : p == DeviceProgram::User ? QStringLiteral("User")
                                                                     : p == DeviceProgram::Arturia ? QStringLiteral("Arturia")
                                                                                                   : QString::number(st.value)));
            setWrongMode(p != DeviceProgram::Daw);
            return;
        }
        const cs_event e = m_model ? cs_decode_mmc(m_model, b, static_cast<size_t>(msg.size())) : cs_event{};
        if (e.kind == CS_EV_BUTTON) {
            emit midiLogged(true, msg, QStringLiteral("%1 (MMC)").arg(buttonName(e.index)));
            emit buttonChanged(e.index, true);
            return;
        }
        emit midiLogged(true, msg, QStringLiteral("SysEx"));
        return;
    }
    handleChannel(msg);
}

bool MiniLabDevice::keyLabCommand(int status, int d1, int d2, const QByteArray& msg) {
    // The KeyLab buttons labsupport leaves out, in their DAW program on channel 1. The numbers are those of
    // Arturia's own FL Studio scripts for each keyboard; the two families differ from Save on.
    const int fam = family();
    if (fam == CS_FAMILY_MINILAB37 && status == 0xB0 && d1 == 102) {   // its Transport pad bank's metronome pad
        m_lastActivity.restart();
        emit midiLogged(true, msg, QStringLiteral("Metronome pad %1").arg(d2 ? QStringLiteral("down") : QStringLiteral("up")));
        emit commandButton(Metronome, d2 >= 64);
        return true;
    }
    if ((fam != CS_FAMILY_KEYLAB_ESSENTIAL_MK3 && fam != CS_FAMILY_KEYLAB_MK3) || status != 0xB0) return false;
    const bool essential = fam == CS_FAMILY_KEYLAB_ESSENTIAL_MK3;
    // The KeyLab mk3 tells when a knob or fader is touched (knobs 1-8: CC 8-15; faders 1-8: CC 28-31 and 33-36;
    // knob 9 and fader 9: CC 38 and 37): nothing to play.
    if (!essential && ((d1 >= 8 && d1 <= 15) || (d1 >= 28 && d1 <= 38 && d1 != 32))) {
        emit midiLogged(true, msg, QStringLiteral("Touch CC %1 %2").arg(d1).arg(d2 ? QStringLiteral("on") : QStringLiteral("off")));
        return true;
    }
    const bool down = d2 >= 64;
    int command = -1;
    QString name;
    if (d1 == 23) {   // Tap: the same as the MiniLab's Shift + Pad 8
        emit midiLogged(true, msg, QStringLiteral("Tap tempo %1").arg(down ? QStringLiteral("down") : QStringLiteral("up")));
        emit buttonChanged(CS_BTN_TAP, down);
        return true;
    }
    if (d1 == 27) {
        command = Metronome;
        name = QStringLiteral("Metronome");
    } else if (d1 >= (essential ? 40 : 41) && d1 <= (essential ? 43 : 44)) {
        static const Command order[4] = {Save, Quantize, Undo, Redo};
        static const char* names[4] = {"Save", "Quantize", "Undo", "Redo"};
        const int i = d1 - (essential ? 40 : 41);
        command = order[i];
        name = QString::fromLatin1(names[i]);
    } else if (essential && (d1 == 118 || d1 == 119)) {
        command = d1 == 118 ? Bank : Part;
        name = d1 == 118 ? QStringLiteral("Bank") : QStringLiteral("Part");
    } else {
        return false;
    }
    m_lastActivity.restart();
    emit midiLogged(true, msg, QStringLiteral("%1 button %2").arg(name, down ? QStringLiteral("down") : QStringLiteral("up")));
    // The pad bank may have changed (its lights are ignored while it is hidden): all of them sent again.
    if (!down && (command == Bank || command == Part)) QTimer::singleShot(150, this, &MiniLabDevice::relightPads);
    emit commandButton(command, down);
    return true;
}

int MiniLabDevice::keyCount() const { return keyCountOf(m_model); }

void MiniLabDevice::handleChannel(const QByteArray& msg) {
    const auto at = [&](int i) { return i < msg.size() ? static_cast<uint8_t>(msg[i]) : 0; };
    const int status = at(0), d1 = at(1), d2 = at(2);
    if (status < 0x80 || status >= 0xF0) {
        emit midiLogged(true, msg, QStringLiteral("System message"));
        return;
    }
    const int type = status & 0xF0;
    const int channel = (status & 0x0F) + 1;
    m_lastActivity.restart();

    if (keyLabCommand(status, d1, d2, msg)) return;
    if (m_model && (cs_other_mode(m_model, status, d1, d2) || (family() == CS_FAMILY_MINILAB3 && isUserProgramControl(status, d1)))) {
        emit midiLogged(true, msg, QStringLiteral("Control of another program (not DAW)"));
        setWrongMode(true);
        return;
    }
    const cs_event e = m_model ? cs_decode(&m_decoder, status, d1, d2, m_clock.elapsed()) : cs_event{};
    if (e.kind != CS_EV_NONE) setWrongMode(false);
    switch (e.kind) {
    case CS_EV_PAD:
        emit midiLogged(true, msg, e.value ? QStringLiteral("Pad %1 pressed, velocity %2").arg(e.index + 1).arg(e.value)
                                           : QStringLiteral("Pad %1 released").arg(e.index + 1));
        // The MiniLab 3 tells its bank by SysEx; the KeyLab Essential mk3 by the pad played (1-8: A, 9-16: B).
        // Its lights of the bank not shown are ignored by the device: sent again when it shows. (The KeyLab mk3
        // shows its 12 DAW pads at once.)
        if (e.value && (family() == CS_FAMILY_KEYLAB_ESSENTIAL_MK3 || family() == CS_FAMILY_MINILAB37) && m_padBank != e.index / 8) {
            m_padBank = e.index / 8;
            relightPads();
            emit padBankChanged(m_padBank);
        }
        emit padChanged(e.index, e.value);
        return;
    case CS_EV_KNOB:
        emit midiLogged(true, msg, QStringLiteral("Knob %1 = %2").arg(e.index + 1).arg(e.value));
        emit knobChanged(e.index, e.value, e.delta);
        return;
    case CS_EV_FADER:
        emit midiLogged(true, msg, QStringLiteral("Fader %1 = %2").arg(e.index + 1).arg(e.value));
        emit faderChanged(e.index, e.value);
        return;
    case CS_EV_ENCODER:
        emit midiLogged(true, msg, QStringLiteral("Main encoder %1%2").arg(e.delta > 0 ? QStringLiteral("+") : QString()).arg(e.delta));
        emit encoderTurned(e.delta);
        return;
    case CS_EV_CLICK:
        emit midiLogged(true, msg, e.value ? QStringLiteral("Main encoder pressed") : QStringLiteral("Main encoder released"));
        emit encoderClicked(e.value != 0);
        return;
    case CS_EV_BUTTON:
        emit midiLogged(true, msg, QStringLiteral("%1 %2").arg(buttonName(e.index), e.value ? QStringLiteral("down") : QStringLiteral("up")));
        emit buttonChanged(e.index, e.value != 0);
        return;
    case CS_EV_SWALLOWED:
        emit midiLogged(true, msg, QStringLiteral("Control (no event of its own)"));
        return;
    case CS_EV_NONE:
        break;
    }
    // Played: keys, touch strips, pedal.
    switch (type) {
    case 0x90:
    case 0x80: {
        const int vel = type == 0x90 ? d2 : 0;
        emit midiLogged(true, msg, vel ? QStringLiteral("Note %1 (%2) on, velocity %3, channel %4").arg(d1).arg(noteName(d1)).arg(vel).arg(channel)
                                       : QStringLiteral("Note %1 (%2) off, channel %3").arg(d1).arg(noteName(d1)).arg(channel));
        emit noteChanged(d1, vel, channel);
        return;
    }
    case 0xE0: {
        const int v = ((d2 << 7) | d1) - 8192;
        emit midiLogged(true, msg, QStringLiteral("Pitch bend %1").arg(v));
        emit pitchBendChanged(v);
        return;
    }
    case 0xB0:
        emit midiLogged(true, msg, QStringLiteral("Control change %1 = %2, channel %3").arg(d1).arg(d2).arg(channel));
        emit controlChanged(channel, d1, d2);
        return;
    case 0xD0:
        emit midiLogged(true, msg, QStringLiteral("Channel pressure %1").arg(d1));
        emit pressureChanged(d1);
        return;
    case 0xA0: {
        // A pad's pressure (about every 7.5 ms while it is held): the pad its note would be.
        if (m_model) {
            cs_decoder probe = m_decoder;   // a copy: the device's own decoder keeps its state
            const cs_event pe = cs_decode(&probe, 0x90 | (status & 0x0F), d1, 1, m_clock.elapsed());
            if (pe.kind == CS_EV_PAD) {
                emit midiLogged(true, msg, QStringLiteral("Pad %1 pressure %2").arg(pe.index + 1).arg(d2));
                emit padPressure(pe.index, d2);
                return;
            }
        }
        emit midiLogged(true, msg, QStringLiteral("Key pressure %1 (%2) = %3").arg(d1).arg(noteName(d1)).arg(d2));
        return;
    }
    case 0xC0:
        emit midiLogged(true, msg, QStringLiteral("Program change %1, channel %2").arg(d1 + 1).arg(channel));
        return;
    default:
        emit midiLogged(true, msg, QString());
    }
}

} // namespace rt::device
