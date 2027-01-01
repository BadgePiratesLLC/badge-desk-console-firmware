// Host stand-in for the one CardStore function TwemojiIcons needs. The real
// CardStore.cpp is NVS-backed (Preferences/ArduinoJson) and not built here.
// The name table is copied from src/Console/CardStore.cpp (kIconTable).
#include "Console/CardStore.h"

namespace CardStore {
const char* cardIconToString(CardIcon icon) {
    switch (icon) {
        case CardIcon::WeatherSunny: return "weather-sunny";
        case CardIcon::Football: return "football";
        case CardIcon::StockUp: return "stock-up";
        case CardIcon::StockDown: return "stock-down";
        case CardIcon::Anthropic: return "anthropic";
        case CardIcon::OpenAI: return "openai";
        case CardIcon::Home: return "home";
        case CardIcon::Lightbulb: return "lightbulb";
        case CardIcon::WeatherCloudy: return "weather-cloudy";
        case CardIcon::WeatherRain: return "weather-rain";
        case CardIcon::WeatherSnow: return "weather-snow";
        case CardIcon::Basketball: return "basketball";
        case CardIcon::Baseball: return "baseball";
        case CardIcon::Hockey: return "hockey";
        case CardIcon::Clock: return "clock";
        default: return "none";
    }
}
} // namespace CardStore
