#include "elm327.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <mutex>

// ---------------------------------------------------------------------------
//  Utilidades de texto
// ---------------------------------------------------------------------------
std::string ELM327::toUpper(std::string s) {
    for (auto& c : s)
        c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return s;
}

bool ELM327::isHex(const std::string& s) {
    if (s.empty()) return false;
    for (char c : s)
        if (!std::isxdigit(static_cast<unsigned char>(c))) return false;
    return true;
}

std::vector<uint8_t> ELM327::hexToBytes(const std::string& s) {
    std::vector<uint8_t> out;
    if (s.size() % 2 != 0) return out;
    for (size_t i = 0; i < s.size(); i += 2)
        out.push_back(static_cast<uint8_t>(
            std::strtoul(s.substr(i, 2).c_str(), nullptr, 16)));
    return out;
}

// ---------------------------------------------------------------------------
//  Constructor / configuración
// ---------------------------------------------------------------------------
ELM327::ELM327(MCP2515* can, Vehicle* veh, Console* console)
    : can(can), veh(veh), console(console) {
    setDefaults();
}

void ELM327::setDefaults() {
    echo = false;          // eco apagado por defecto (consola más limpia)
    linefeeds = false;
    headers = false;
    spaces = true;
    responsesOn = true;
    protocol = 6;          // ISO 15765-4 (CAN 11-bit / 500 kbps)
    protocolAuto = true;
    txId = 0x7DF;
    rxId = 0x7E8;
}

// ---------------------------------------------------------------------------
//  Formato de salida
// ---------------------------------------------------------------------------
std::string ELM327::terminator() const {
    return linefeeds ? "\r\n" : "\r";
}

std::string ELM327::formatPayload(const std::vector<uint8_t>& payload) const {
    std::string s;
    if (headers) {
        char buf[8];
        std::snprintf(buf, sizeof(buf), "%03X ", rxId);
        s += buf;
    }
    for (size_t i = 0; i < payload.size(); ++i) {
        if (i && spaces) s += ' ';
        char b[4];
        std::snprintf(b, sizeof(b), "%02X", payload[i]);
        s += b;
    }
    return s;
}

// ---------------------------------------------------------------------------
//  Comandos AT
// ---------------------------------------------------------------------------
std::string ELM327::handleAt(const std::string& cmd) {
    if (cmd == "ATZ" || cmd == "ATRST") { setDefaults(); return "ELM327 v1.5"; }
    if (cmd == "ATI")  return "ELM327 v1.5";
    if (cmd == "AT@1") return "OBDII to RS232 Interpreter";
    if (cmd == "AT@2") return "Prisma ECU Emulator v1.0";
    if (cmd == "AT@3") return "Prisma ECU Emulator";
    if (cmd == "ATD")  { setDefaults(); return "OK"; }

    if (cmd == "ATE0") { echo = false; return "OK"; }
    if (cmd == "ATE1") { echo = true;  return "OK"; }
    if (cmd == "ATL0") { linefeeds = false; return "OK"; }
    if (cmd == "ATL1") { linefeeds = true;  return "OK"; }
    if (cmd == "ATH0") { headers = false; return "OK"; }
    if (cmd == "ATH1") { headers = true;  return "OK"; }
    if (cmd == "ATS0") { spaces = false; return "OK"; }
    if (cmd == "ATS1") { spaces = true;  return "OK"; }
    if (cmd == "ATR0") { responsesOn = false; return "OK"; }
    if (cmd == "ATR1") { responsesOn = true;  return "OK"; }

    if (cmd == "ATRV") {
        std::lock_guard<std::mutex> lk(veh->mtx);
        char b[16];
        std::snprintf(b, sizeof(b), "%.1fV", veh->value("voltaje_bateria"));
        return b;
    }

    if (cmd == "ATDPN") return protocolAuto ? "A6" : "6";
    if (cmd == "ATDP")  return protocolAuto
                             ? "AUTO, ISO 15765-4 (CAN 11/500)"
                             : "ISO 15765-4 (CAN 11/500)";

    // ATSP0 (auto) / ATSPn (protocolo específico; físicamente solo funciona el 6)
    if (cmd.rfind("ATSP", 0) == 0) {
        protocolAuto = true;
        if (cmd.size() > 4) {
            const char c = cmd[4];
            if (c != '0' && c != 'A') {
                protocolAuto = false;
                protocol = (c >= '0' && c <= '9') ? (c - '0') : (c - 'A' + 10);
            }
        }
        return "OK";
    }

    // ATSHxxxx: fijar ID de petición (3 dígitos hex = ID estándar de 11 bits)
    if (cmd.rfind("ATSH", 0) == 0) {
        const std::string hex = cmd.substr(4);
        if (hex.size() == 3 && isHex(hex))
            txId = static_cast<uint16_t>(std::strtoul(hex.c_str(), nullptr, 16));
        return "OK";
    }
    // ATCRAxxxx: fijar ID de respuesta
    if (cmd.rfind("ATCRA", 0) == 0) {
        const std::string hex = cmd.substr(5);
        if (hex.size() == 3 && isHex(hex))
            rxId = static_cast<uint16_t>(std::strtoul(hex.c_str(), nullptr, 16));
        return "OK";
    }

    // Comandos aceptados por compatibilidad (sin efecto en el emulador)
    if (cmd == "ATAL" || cmd == "ATAR" || cmd == "ATBI" || cmd == "ATBD" ||
        cmd == "ATCAF0" || cmd == "ATCAF1" || cmd == "ATCFC0" ||
        cmd == "ATCFC1" || cmd == "ATCEA" || cmd == "ATIGN" || cmd == "ATWM" ||
        cmd == "ATBRT" || cmd == "ATBRD" || cmd == "ATAT1" || cmd == "ATAT2")
        return "OK";
    if (cmd.rfind("ATST", 0) == 0 || cmd.rfind("ATCM", 0) == 0 ||
        cmd.rfind("ATTP", 0) == 0)
        return "OK";

    return "?";
}

// ---------------------------------------------------------------------------
//  Procesamiento de una línea (consola ELM327 del menú)
// ---------------------------------------------------------------------------
std::string ELM327::process(const std::string& raw) {
    std::string line = raw;
    while (!line.empty() && (line.back() == '\r' || line.back() == '\n' ||
                             line.back() == '>'))
        line.pop_back();
    const size_t b = line.find_first_not_of(" \t");
    if (b == std::string::npos) return "";
    line = line.substr(b);

    const std::string cmd = toUpper(line);
    std::string out;
    if (echo) out += line + "\r";

    if (cmd.rfind("AT", 0) == 0) {
        out += handleAt(cmd) + terminator();
        return out;
    }
    if (!isHex(cmd)) { out += "?" + terminator(); return out; }

    const std::vector<uint8_t> bytes = hexToBytes(cmd);
    if (bytes.empty() || bytes[0] > 0x0A) {
        out += "?" + terminator();
        return out;
    }

    const uint8_t mode = bytes[0];
    const bool modeOnly = (mode == 0x03 || mode == 0x04 || mode == 0x07 ||
                           mode == 0x0A);
    std::vector<uint8_t> pids(bytes.begin() + 1, bytes.end());
    if (pids.empty()) {
        if (modeOnly) pids.push_back(0x00);
        else { out += "?" + terminator(); return out; }
    }

    for (uint8_t pid : pids) {
        // 1) Publicar la petición en el bus (la verá un escáner conectado).
        CanFrame req;
        req.id = txId;
        req.dlc = modeOnly ? 2 : 3;
        req.data[0] = req.dlc - 1;            // PCI: nº de bytes siguientes
        req.data[1] = mode;
        req.data[2] = modeOnly ? 0x00 : pid;
        can->sendMessage(req, 20);            // puede fallar sin otro nodo (ACK)

        if (!responsesOn) continue;           // ATR0: no mostrar respuestas

        // 2) Responder localmente: somos la propia ECU.
        uint8_t payload[64];
        int plen = 0;
        if (!getObdResponse(mode, pid, payload, plen)) {
            out += "NO DATA" + terminator();
            continue;
        }
        const std::vector<uint8_t> p(payload, payload + plen);
        sendIsoTp(rxId, p);
        out += formatPayload(p) + terminator();
    }
    return out;
}

// ---------------------------------------------------------------------------
//  Peticiones recibidas por CAN (escáner externo)
// ---------------------------------------------------------------------------
void ELM327::handleCanRequest(const CanFrame& f) {
    if (f.dlc < 1) return;
    const uint8_t pci = f.data[0];
    const int len = pci & 0x0F;
    // Solo peticiones single-frame de 1-2 bytes (modo [y PID]).
    if ((pci & 0xF0) != 0x00 || len < 1 || len > 2) return;

    const uint8_t mode = f.data[1];
    const uint8_t pid = (len == 2) ? f.data[2] : 0x00;

    uint8_t payload[64];
    int plen = 0;
    if (!getObdResponse(mode, pid, payload, plen))
        return;   // PID sin soporte: el escáner mostrará NO DATA (timeout)

    const std::vector<uint8_t> p(payload, payload + plen);
    sendIsoTp(rxId, p);

    if (console) {
        char hdr[32];
        std::snprintf(hdr, sizeof(hdr), "OBD> req %02X %02X -> ", mode, pid);
        console->println(std::string(hdr) + formatPayload(p));
    }
}

// Monitor: tramas 0x7E8 que circulan por el bus.
void ELM327::handleCanResponse(const CanFrame& f) {
    if (!console) return;
    std::string s = "OBD> RX 7E8";
    for (int i = 0; i < static_cast<int>(f.dlc); ++i) {
        char b[8];
        std::snprintf(b, sizeof(b), " %02X", f.data[i]);
        s += b;
    }
    console->println(s);
}

// ---------------------------------------------------------------------------
//  Generación de respuestas OBD2
// ---------------------------------------------------------------------------
bool ELM327::getObdResponse(uint8_t mode, uint8_t pid, uint8_t* out, int& len) {
    switch (mode) {
        case 0x01:
        case 0x02: return getMode01(mode, pid, out, len);
        case 0x03: out[0] = 0x43; out[1] = 0x00; len = 2; return true;  // sin DTC
        case 0x04: out[0] = 0x44; len = 1; return true;                // DTCs borrados
        case 0x07: out[0] = 0x47; out[1] = 0x00; len = 2; return true;  // pendientes
        case 0x0A: out[0] = 0x4A; out[1] = 0x00; len = 2; return true;  // permanentes
        case 0x09: return getMode09(pid, out, len);
        default:   return false;
    }
}

bool ELM327::getMode01(uint8_t mode, uint8_t pid, uint8_t* out, int& len) {
    std::lock_guard<std::mutex> lk(veh->mtx);
    out[0] = (mode == 0x02) ? 0x42 : 0x41;   // datos actuales / freeze frame
    out[1] = pid;

    const auto u8 = [](double v) {
        return static_cast<uint8_t>(std::lround(std::max(0.0, v)));
    };
    const auto v = [&](const std::string& k) { return veh->value(k); };

    switch (pid) {
        case 0x00:   // PIDs 01-20 soportados
            out[2] = 0xB8; out[3] = 0x3B; out[4] = 0xA0; out[5] = 0x12;
            len = 6; return true;
        case 0x01:   // estado de monitores (MIL apagado, 0 DTCs)
            out[2] = 0x00; out[3] = 0x00; out[4] = 0x00; out[5] = 0x00;
            len = 6; return true;
        case 0x03:   // estado del sistema de combustible
            out[2] = veh->engineOn() ? 0x02 : 0x01;   // lazo cerrado / abierto
            out[3] = 0x00;
            len = 4; return true;
        case 0x04: out[2] = u8(v("carga_motor") * 255.0 / 100.0); len = 3; return true;
        case 0x05: out[2] = u8(v("temp_refrigerante") + 40.0);    len = 3; return true;
        case 0x0B: out[2] = u8(v("map"));                         len = 3; return true;
        case 0x0C: {
            const uint16_t r = static_cast<uint16_t>(v("rpm") / 4.0);
            out[2] = static_cast<uint8_t>(r >> 8);
            out[3] = static_cast<uint8_t>(r & 0xFF);
            len = 4; return true;
        }
        case 0x0D: out[2] = u8(v("velocidad"));                   len = 3; return true;
        case 0x0F: out[2] = u8(v("temp_admision") + 40.0);        len = 3; return true;
        case 0x10: {
            const uint16_t m = static_cast<uint16_t>(v("maf") * 100.0);
            out[2] = static_cast<uint8_t>(m >> 8);
            out[3] = static_cast<uint8_t>(m & 0xFF);
            len = 4; return true;
        }
        case 0x11: out[2] = u8(v("mariposa") * 255.0 / 100.0);    len = 3; return true;
        case 0x13: out[2] = u8(v("sonda_o2") * 200.0); out[3] = 0x80; len = 4; return true;
        case 0x1C: out[2] = 0x06;   // ISO 15765-4 CAN
                  len = 3; return true;
        case 0x1F: {
            const uint16_t rt = static_cast<uint16_t>(
                std::min(v("tiempo_motor"), 65535.0));
            out[2] = static_cast<uint8_t>(rt >> 8);
            out[3] = static_cast<uint8_t>(rt & 0xFF);
            len = 4; return true;
        }
        case 0x21:
        case 0x31: {
            const uint32_t km = static_cast<uint32_t>(v("distancia"));
            out[2] = static_cast<uint8_t>(km >> 24);
            out[3] = static_cast<uint8_t>(km >> 16);
            out[4] = static_cast<uint8_t>(km >> 8);
            out[5] = static_cast<uint8_t>(km & 0xFF);
            len = 6; return true;
        }
        case 0x2F: out[2] = u8(v("nivel_combustible") * 255.0 / 100.0); len = 3; return true;
        case 0x42: out[2] = u8(v("voltaje_bateria") / 0.8);            len = 3; return true;
        case 0x45: out[2] = u8(v("mariposa") * 255.0 / 100.0);         len = 3; return true;
        case 0x46: out[2] = u8(v("temp_ambiente") + 40.0);             len = 3; return true;
        case 0x49: out[2] = u8(std::min(v("mariposa") + 5.0, 100.0) * 255.0 / 100.0);
                  len = 3; return true;
        case 0x4C: out[2] = u8(v("mariposa") * 255.0 / 100.0);         len = 3; return true;
        // PID personalizado 0x4E: marcha (0=N, 1-5, 6=R)
        case 0x4E: out[2] = static_cast<uint8_t>(v("marcha"));         len = 3; return true;
        case 0x5C: out[2] = u8(v("temp_aceite") + 40.0);               len = 3; return true;
        default:   return false;
    }
}

bool ELM327::getMode09(uint8_t pid, uint8_t* out, int& len) {
    switch (pid) {
        case 0x00:   // PIDs de modo 09 soportados: 02 (VIN), 04 (CALID), 0A (ECU)
            out[0] = 0x49; out[1] = 0x00;
            out[2] = 0x50; out[3] = 0x40; out[4] = 0x00; out[5] = 0x00;
            len = 6; return true;
        case 0x02: { // VIN (17 caracteres) -> multi-frame ISO-TP
            static const char* vin = "9BGKS48D0XC000001";
            out[0] = 0x49; out[1] = 0x02; out[2] = 0x01;
            for (int i = 0; i < 17; ++i) out[3 + i] =
                static_cast<uint8_t>(vin[i]);
            len = 20; return true;
        }
        case 0x04: { // ID de calibración
            static const char* cal = "12647587";
            out[0] = 0x49; out[1] = 0x04;
            for (int i = 0; i < 8; ++i) out[2 + i] =
                static_cast<uint8_t>(cal[i]);
            len = 10; return true;
        }
        case 0x0A: { // Nombre de la ECU
            static const char* name = "GM PRISMA 1.4";
            out[0] = 0x49; out[1] = 0x0A; out[2] = 0x01;
            for (int i = 0; i < 13; ++i) out[3 + i] =
                static_cast<uint8_t>(name[i]);
            len = 16; return true;
        }
        default: return false;
    }
}

// ---------------------------------------------------------------------------
//  ISO-TP (ISO 15765-2): single frame o multi-frame (FF + FC + CF)
// ---------------------------------------------------------------------------
bool ELM327::sendIsoTp(uint16_t id, const std::vector<uint8_t>& payload,
                       int fcTimeoutMs) {
    // Single frame: PCI = longitud (1-7 bytes).
    if (payload.size() <= 7) {
        CanFrame f;
        f.id = id;
        f.dlc = static_cast<uint8_t>(1 + payload.size());
        f.data[0] = static_cast<uint8_t>(payload.size());
        for (size_t i = 0; i < payload.size(); ++i)
            f.data[1 + i] = payload[i];
        return can->sendMessage(f, 50);
    }

    // Primer frame (FF): PCI 0x10 | longitud alta, luego longitud baja y 6 bytes.
    CanFrame ff;
    ff.id = id;
    const size_t n0 = std::min<size_t>(6, payload.size());
    ff.dlc = static_cast<uint8_t>(2 + n0);
    ff.data[0] = 0x10 | static_cast<uint8_t>((payload.size() >> 8) & 0x0F);
    ff.data[1] = static_cast<uint8_t>(payload.size() & 0xFF);
    for (size_t i = 0; i < n0; ++i) ff.data[2 + i] = payload[i];
    if (!can->sendMessage(ff, 50)) return false;

    // Esperar el control de flujo (FC, PCI 0x30) del receptor.
    const uint32_t t0 = nowMs();
    bool gotFc = false;
    while (nowMs() - t0 < static_cast<uint32_t>(fcTimeoutMs)) {
        CanFrame r;
        if (can->receiveMessage(r) && r.id == id &&
            (r.data[0] & 0xF0) == 0x30) {
            gotFc = true;
            break;
        }
        bcm2835_delayMicroseconds(1000);
    }
    if (!gotFc) return false;

    // Marcos consecutivos (CF): PCI 0x20 | secuencia, 7 bytes cada uno.
    size_t offset = n0;
    uint8_t seq = 1;
    while (offset < payload.size()) {
        CanFrame cf;
        cf.id = id;
        const size_t m = std::min<size_t>(7, payload.size() - offset);
        cf.dlc = static_cast<uint8_t>(1 + m);
        cf.data[0] = 0x20 | (seq & 0x0F);
        for (size_t i = 0; i < m; ++i) cf.data[1 + i] = payload[offset + i];
        if (!can->sendMessage(cf, 50)) return false;
        offset += m;
        ++seq;
        bcm2835_delayMicroseconds(500);
    }
    return true;
}
