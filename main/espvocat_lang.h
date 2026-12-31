#pragma once
// i18n do firmware do ESPVOCAT para as strings proprias (menu/notificacoes).
// PT-BR e o idioma nativo; ZH usa textos em ingles na tela (fonte latina) e a
// fala em chines vem da ponte.
#include <cstdint>
#include <string>

#include "settings.h"

enum class EspVocatLang : uint8_t { PT = 0, EN = 1, ES = 2, ZH = 3 };

namespace espvocat_i18n {

inline EspVocatLang& current() {
    static EspVocatLang lang = EspVocatLang::PT;
    return lang;
}

inline const char* code(EspVocatLang l) {
    switch (l) {
    case EspVocatLang::EN: return "en-US";
    case EspVocatLang::ES: return "es-ES";
    case EspVocatLang::ZH: return "zh-CN";
    default: return "pt-BR";
    }
}

inline EspVocatLang from_code(const std::string& c) {
    if (c == "en-US" || c == "en" || c == "en-us" || c == "en-US") return EspVocatLang::EN;
    if (c == "es-ES" || c == "es" || c == "es-es") return EspVocatLang::ES;
    if (c == "zh-CN" || c == "zh" || c == "zh-cn") return EspVocatLang::ZH;
    return EspVocatLang::PT;
}

inline const char* code() { return code(current()); }

inline const char* display_name(EspVocatLang l) {
    switch (l) {
    case EspVocatLang::EN: return "English (US)";
    case EspVocatLang::ES: return "Espanol (ES)";
    case EspVocatLang::ZH: return "Chinese (spoken)";
    default: return "Portugues (Brasil)";
    }
}

inline const char* display_name() { return display_name(current()); }

inline void load() {
    Settings s("espvocat", false);
    std::string c = s.GetString("language", "pt-BR");
    current() = from_code(c);
}

inline void store(EspVocatLang l) {
    current() = l;
    Settings s("espvocat", true);
    s.SetString("language", code(l));
}

inline void set_from_code(const std::string& c) { store(from_code(c)); }

inline EspVocatLang next(EspVocatLang l) {
    return static_cast<EspVocatLang>((static_cast<uint8_t>(l) + 1) % 4);
}

enum class Str : uint8_t {
    TOAST_HERE,
    TOAST_SLEEP,
    STATUS_FMT,
    STATUS_FULL,
    STATUS_CHARGING,
    STATUS_BATTERY,
    STATUS_NO_READING,
    NET_FMT,
    NET_NONE,
    NET_NO_IP,
    LEAVING_WIFI,
    LANG_CHANGED_FMT,
};

inline const char* str(Str k, EspVocatLang l) {
    if (l == EspVocatLang::ZH) {
        l = EspVocatLang::EN;  // fonte latina na tela
    }
    switch (k) {
    case Str::TOAST_HERE:
        return l == EspVocatLang::EN ? "Hey! I'm here."
             : l == EspVocatLang::ES ? "\xC2\xA1Hola! Estoy aqu\xC3\xAD."
                                     : "Opa! Estou aqui.";
    case Str::TOAST_SLEEP:
        return l == EspVocatLang::EN ? "Getting sleepy... turning off the screen."
             : l == EspVocatLang::ES ? "Tengo sue\xC3\xB1o... voy a apagar la pantalla."
                                     : "To com sono... vou apagar a tela.";
    case Str::STATUS_FMT:
        return l == EspVocatLang::EN ? "Battery %d%% (%s) | Volume %d%%"
             : l == EspVocatLang::ES ? "Bater\xC3\xAD" "a %d%% (%s) | Volumen %d%%"
                                     : "Bateria %d%% (%s) | Volume %d%%";
    case Str::STATUS_FULL:
        return l == EspVocatLang::EN ? "full on USB"
             : l == EspVocatLang::ES ? "llena en USB" : "cheia na USB";
    case Str::STATUS_CHARGING:
        return l == EspVocatLang::EN ? "charging"
             : l == EspVocatLang::ES ? "cargando" : "carregando";
    case Str::STATUS_BATTERY:
        return l == EspVocatLang::EN ? "on battery"
             : l == EspVocatLang::ES ? "en bater\xC3\xAD" "a" : "na bateria";
    case Str::STATUS_NO_READING:
        return l == EspVocatLang::EN ? "Battery unreadable | Volume %d%%"
             : l == EspVocatLang::ES ? "Bater\xC3\xAD" "a sin lectura | Volumen %d%%"
                                     : "Bateria sem leitura | Volume %d%%";
    case Str::NET_FMT:
        return l == EspVocatLang::EN ? "Network %s | IP %s | %d dBm"
             : l == EspVocatLang::ES ? "Red %s | IP %s | %d dBm"
                                     : "Rede %s | IP %s | %d dBm";
    case Str::NET_NONE:
        return l == EspVocatLang::EN ? "no network"
             : l == EspVocatLang::ES ? "sin red" : "sem rede";
    case Str::NET_NO_IP:
        return l == EspVocatLang::EN ? "no IP"
             : l == EspVocatLang::ES ? "sin IP" : "sem IP";
    case Str::LEAVING_WIFI:
        return l == EspVocatLang::EN ? "Leaving Wi-Fi mode..."
             : l == EspVocatLang::ES ? "Saliendo del modo Wi-Fi..." : "Saindo do modo Wi-Fi...";
    case Str::LANG_CHANGED_FMT:
        return l == EspVocatLang::EN ? "Language: %s" : "Idioma: %s";
    }
    return "";
}

inline const char* str(Str k) { return str(k, current()); }

}  // namespace espvocat_i18n
