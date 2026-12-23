// PROGRAM DLA ŻÓŁTEJ PŁYTKI (ESP32-2432S028).
// Odbiera dane z MCU i pokazuje je na ekranie.
// Biblioteka: LovyanGFX. Płytka w Arduino IDE: "ESP32 Dev Module".
//
// Linia z danymi wygląda tak: DANE;nazwa;wartosc
//
// Dioda RGB z tyłu płytki pokazuje wybrany sterownik ekranu:
// niebieska = ST7789, czerwona = ILI9341.
// Krótkie naciśnięcie BOOT zmienia sterownik i zapamiętuje wybór.
 
#include <LovyanGFX.hpp>
#include <Preferences.h>
 
const int PIN_RX = 27;                      // z GPIO25 w MCU
const int PIN_TX = 22;                      // do GPIO33 w MCU
const unsigned long LIMIT_CISZY_MS = 3000;  // po tylu ms bez danych: "Brak danych"
const unsigned int MAX_DLUGOSC_LINII = 80;
 
const int PIN_PODSWIETLENIE = 21;
const int PIN_BOOT = 0;
const int PIN_LED_CZERWONA = 4;             // diody świecą przy stanie LOW
const int PIN_LED_ZIELONA = 16;
const int PIN_LED_NIEBIESKA = 17;
 
lgfx::Bus_SPI szyna;
lgfx::Panel_ST7789 panelST;
lgfx::Panel_ILI9341 panelILI;
lgfx::LGFX_Device ekran;
Preferences pamiec;
bool sterownikILI = false;
bool ekranDziala = false;
bool saDane = false;
unsigned long czasOstatnichDanych = 0;
String linia;
 
// Pisze wyśrodkowany tekst i zamazuje poprzedni w tym samym wierszu.
void napisz(const String &tekst, int y, const lgfx::IFont *czcionka, uint32_t kolor) {
  if (!ekranDziala) return;
  ekran.setFont(czcionka);
  ekran.setTextColor(kolor, (uint32_t)0x000000);
  ekran.setTextPadding(ekran.width());
  ekran.drawString(tekst, ekran.width() / 2, y);
}
 
void pokazStan(const char *tekst, uint32_t kolor) {
  napisz(tekst, 210, &fonts::FreeSans12pt7b, kolor);
}
 
bool uruchomEkran() {
  pinMode(PIN_PODSWIETLENIE, OUTPUT);
  digitalWrite(PIN_PODSWIETLENIE, HIGH);
 
  auto s = szyna.config();
  s.spi_host = SPI2_HOST;
  s.freq_write = 20000000;
  s.freq_read = 8000000;
  s.dma_channel = SPI_DMA_CH_AUTO;
  s.pin_sclk = 14;
  s.pin_mosi = 13;
  s.pin_miso = 12;
  s.pin_dc = 2;
  szyna.config(s);
 
  lgfx::Panel_LCD &panel = sterownikILI ? (lgfx::Panel_LCD &)panelILI : (lgfx::Panel_LCD &)panelST;
  panel.setBus(&szyna);
  auto p = panel.config();
  p.pin_cs = 15;
  p.pin_rst = -1;
  p.pin_busy = -1;
  p.panel_width = 240;
  p.panel_height = 320;
  p.offset_rotation = sterownikILI ? 2 : 0;
  p.bus_shared = false;
  panel.config(p);
  ekran.setPanel(&panel);
 
  if (!ekran.init()) return false;
  ekran.writeCommand(0x01);  // programowy reset ekranu, bo ekran nie ma osobnego pinu reset
  delay(150);
  return ekran.init();
}
 
void sprawdzPrzyciskBoot() {
  static bool byloPuszczone = false;
  if (digitalRead(PIN_BOOT) == HIGH) {
    byloPuszczone = true;
    return;
  }
  if (!byloPuszczone) return;
  delay(30);
  if (digitalRead(PIN_BOOT) == HIGH) return;  // drgania styków
  while (digitalRead(PIN_BOOT) == LOW) delay(10);
  pamiec.putBool("ili", !sterownikILI);
  ESP.restart();
}
 
void obsluzLinie() {
  int srednik = linia.indexOf(';', 5);
  if (!linia.startsWith("DANE;") || srednik < 0) return;  // zakłócenia pomijamy
 
  napisz(linia.substring(5, srednik), 50, &fonts::FreeSans18pt7b, 0x00FFFF);
  napisz(linia.substring(srednik + 1), 120, &fonts::FreeSansBold24pt7b, 0xFFFFFF);
  if (!saDane) pokazStan("Polaczono z MCU", 0x00FF00);
 
  saDane = true;
  czasOstatnichDanych = millis();
  Serial.println("Odebrano: " + linia);
  Serial2.println(ekranDziala ? "OK" : "BRAK_EKRANU");
}
 
void setup() {
  Serial.begin(115200);
 
  pinMode(PIN_BOOT, INPUT_PULLUP);
  pamiec.begin("ekran", false);
  sterownikILI = pamiec.getBool("ili", false);
 
  pinMode(PIN_LED_CZERWONA, OUTPUT);
  pinMode(PIN_LED_ZIELONA, OUTPUT);
  pinMode(PIN_LED_NIEBIESKA, OUTPUT);
  digitalWrite(PIN_LED_CZERWONA, sterownikILI ? LOW : HIGH);
  digitalWrite(PIN_LED_ZIELONA, HIGH);
  digitalWrite(PIN_LED_NIEBIESKA, sterownikILI ? HIGH : LOW);
 
  ekranDziala = uruchomEkran();
  if (ekranDziala) {
    ekran.setRotation(1);  // poziomo: 320 x 240
    ekran.fillScreen((uint32_t)0x000000);
    ekran.setTextDatum(middle_center);
  }
  Serial.printf("Zolta plytka, sterownik %s, uruchomienie ekranu: %s\n",
                sterownikILI ? "ILI9341" : "ST7789", ekranDziala ? "OK" : "BLAD");
  pokazStan("Czekam na dane z MCU", 0xFFFF00);
 
  Serial2.begin(115200, SERIAL_8N1, PIN_RX, PIN_TX);
}
 
void loop() {
  sprawdzPrzyciskBoot();
 
  while (Serial2.available()) {
    char znak = Serial2.read();
    if (znak == '\n') {
      linia.trim();
      obsluzLinie();
      linia = "";
    } else if (linia.length() < MAX_DLUGOSC_LINII) {
      linia += znak;
    }
  }
 
  if (saDane && millis() - czasOstatnichDanych > LIMIT_CISZY_MS) {
    saDane = false;
    pokazStan("Brak danych z MCU", 0xFF0000);
    Serial.println("Brak danych z MCU.");
  }
}
 