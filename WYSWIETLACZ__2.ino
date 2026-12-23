// PROGRAM DLA ŻÓŁTEJ PŁYTKI (ESP32-2432S028).
// Odbiera dane z MCU i pokazuje je na ekranie.
// Biblioteka: LovyanGFX. Płytka w Arduino IDE: "ESP32 Dev Module".
//
// Linia z danymi wygląda tak:    DANE;nazwa;wartosc
// Zapowiedź obrazu wygląda tak:  OBRAZ;rozmiar_w_bajtach;nazwa;suma_kontrolna
// Pliki PNG i JPG leżą w MCU. Żółta płytka pobiera je po kawałku w trakcie
// rysowania, dlatego nie potrzebuje karty SD ani miejsca na cały plik.
//
// Obraz szerszy niż wyższy jest pokazywany poziomo, a wyższy niż szerszy pionowo.
//
// Dioda RGB z tyłu płytki pokazuje wybrany sterownik ekranu:
// niebieska = ST7789, czerwona = ILI9341.
// Krótkie naciśnięcie BOOT zmienia sterownik i zapamiętuje wybór.
 
#include <LovyanGFX.hpp>
#include <Preferences.h>
#include <esp_rom_crc.h>
 
const int PIN_RX = 27;                      // z GPIO25 w MCU
const int PIN_TX = 22;                      // do GPIO33 w MCU
const unsigned long LIMIT_CISZY_MS = 3000;  // po tylu ms bez danych: "Brak danych"
const unsigned int MAX_DLUGOSC_LINII = 120;
 
const unsigned long PREDKOSC_UART = 460800;  // taka sama musi być w programie MCU
const uint32_t ROZMIAR_BLOKU = 1024;         // taki sam musi być w programie MCU
const int LICZBA_PROB = 5;                   // tyle razy pobieramy uszkodzony blok
 
// Jeśli obraz jest do góry nogami względem obudowy, zmień 1 na 3 albo 0 na 2.
const int OBROT_POZIOMY = 1;                 // 320 x 240
const int OBROT_PIONOWY = 0;                 // 240 x 320
 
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
bool naEkranieObraz = false;
String linia;
 
struct InfoObrazu {
  bool png = false;
  uint32_t szerokosc = 0;
  uint32_t wysokosc = 0;
  int obrotExif = 0;  // o ile ćwierćobrotów w prawo trzeba obrócić zdjęcie z telefonu
};
 
// Plik leżący w MCU. Biblioteka graficzna czyta go jak zwykły plik,
// a potrzebne bloki są pobierane przez UART. Blok kończy się sumą CRC32,
// liczoną od numeru pierwszego bajtu, więc wykrywa też niewłaściwy kawałek pliku.
struct PlikZMcu : public lgfx::DataWrapper {
  uint32_t rozmiar;
  uint32_t pozycja = 0;
  uint32_t poczatekBloku = 0;
  uint32_t dlugoscBloku = 0;  // 0 = nie mamy jeszcze żadnego bloku
  bool bladPrzesylania = false;
  uint8_t blok[ROZMIAR_BLOKU + 4];
 
  PlikZMcu(uint32_t rozmiarPliku) : rozmiar(rozmiarPliku) {}
 
  bool pobierzBlok(uint32_t poczatek) {
    uint32_t dlugosc = min(ROZMIAR_BLOKU, rozmiar - poczatek);
    dlugoscBloku = 0;
    for (int proba = 0; proba < LICZBA_PROB; proba++) {
      Serial2.printf("CZYTAJ;%u;%u\n", (unsigned)poczatek, (unsigned)dlugosc);
      size_t odebrano = Serial2.readBytes(blok, dlugosc + 4);
      uint32_t crc;
      memcpy(&crc, blok + dlugosc, 4);
      if (odebrano == dlugosc + 4 && crc == esp_rom_crc32_le(poczatek, blok, dlugosc)) {
        poczatekBloku = poczatek;
        dlugoscBloku = dlugosc;
        return true;
      }
      // Czekamy, aż linia ucichnie, i prosimy o ten sam blok jeszcze raz.
      do {
        while (Serial2.available()) Serial2.read();
        delay(30);
      } while (Serial2.available());
    }
    bladPrzesylania = true;
    return false;
  }
 
  int read(uint8_t *bufor, uint32_t ile) override {
    uint32_t odczytano = 0;
    while (odczytano < ile && pozycja < rozmiar && !bladPrzesylania) {
      if (pozycja < poczatekBloku || pozycja >= poczatekBloku + dlugoscBloku) {
        if (!pobierzBlok(pozycja - pozycja % ROZMIAR_BLOKU)) break;
      }
      uint32_t wBloku = pozycja - poczatekBloku;
      uint32_t kawalek = min(ile - odczytano, dlugoscBloku - wBloku);
      memcpy(bufor + odczytano, blok + wBloku, kawalek);
      odczytano += kawalek;
      pozycja += kawalek;
    }
    return odczytano;
  }
  void skip(int32_t ile) override { pozycja += ile; }
  bool seek(uint32_t nowaPozycja) override { pozycja = nowaPozycja; return true; }
  void close() override {}
  int32_t tell() override { return pozycja; }
};
 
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
  p.readable = false;  // przezroczyste PNG rysujemy bez odczytywania ekranu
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
 
// Liczba z pliku: PNG i JPG zapisują najstarszy bajt jako pierwszy.
uint32_t liczba(const uint8_t *b, int bajty, bool odNajstarszego = true) {
  uint32_t wynik = 0;
  for (int i = 0; i < bajty; i++) wynik = (wynik << 8) | b[odNajstarszego ? i : bajty - 1 - i];
  return wynik;
}
 
// Telefony często zapisują zdjęcie bokiem i dopisują w EXIF, jak je obrócić.
int czytajObrotExif(PlikZMcu &plik, uint32_t poczatek, uint32_t koniec) {
  uint8_t b[14];
  plik.seek(poczatek);
  if (plik.read(b, 14) != 14 || memcmp(b, "Exif\0\0", 6) != 0) return 0;
  bool odNajstarszego = b[6] == 'M';
  uint32_t tiff = poczatek + 6;
  uint32_t katalog = tiff + liczba(b + 10, 4, odNajstarszego);
  if (katalog < tiff || katalog >= koniec) return 0;
  plik.seek(katalog);
  if (plik.read(b, 2) != 2) return 0;
  int wpisy = liczba(b, 2, odNajstarszego);
  for (int i = 0; i < wpisy && plik.pozycja + 12 <= koniec; i++) {
    if (plik.read(b, 12) != 12) return 0;
    if (liczba(b, 2, odNajstarszego) != 0x0112) continue;  // 0x0112 = orientacja
    switch (liczba(b + 8, 2, odNajstarszego)) {
      case 3: return 2;
      case 6: return 1;
      case 8: return 3;
      default: return 0;
    }
  }
  return 0;
}
 
// Rozpoznaje format po zawartości pliku i odczytuje wymiary.
// Zwraca pusty tekst albo opis błędu.
String czytajInfo(PlikZMcu &plik, InfoObrazu &info) {
  uint8_t b[24];
  plik.seek(0);
  int odczytano = plik.read(b, 24);
  if (odczytano == 24 && memcmp(b, "\x89PNG\r\n\x1a\n", 8) == 0) {
    info.png = true;
    info.szerokosc = liczba(b + 16, 4);
    info.wysokosc = liczba(b + 20, 4);
  } else if (odczytano == 24 && b[0] == 0xFF && b[1] == 0xD8) {
    // JPG składa się z segmentów: FF, typ, długość (2 bajty), treść.
    uint32_t segment = 2;
    while (info.szerokosc == 0) {
      plik.seek(segment);
      if (plik.read(b, 9) != 9 || b[0] != 0xFF) return "uszkodzony JPG";
      uint8_t typ = b[1];
      if (typ == 0xFF) {  // wypełnienie między segmentami
        segment++;
        continue;
      }
      uint32_t nastepny = segment + 2 + liczba(b + 2, 2);
      if (typ == 0xC0) {
        info.wysokosc = liczba(b + 5, 2);
        info.szerokosc = liczba(b + 7, 2);
        if (info.szerokosc == 0) return "uszkodzony JPG";
      } else if (typ == 0xC2) {
        return "JPG progresywny";
      } else if (typ == 0xD9 || typ == 0xDA) {
        return "uszkodzony JPG";
      } else if (typ == 0xE1 && info.obrotExif == 0) {
        info.obrotExif = czytajObrotExif(plik, segment + 4, nastepny);
      }
      segment = nastepny;
    }
  } else {
    return "to nie PNG ani JPG";
  }
  if (info.szerokosc == 0 || info.wysokosc == 0) return "zle wymiary";
  return "";
}
 
// Pokazuje obraz PNG lub JPG na całym ekranie, z zachowaniem proporcji.
// Obrót ekranu dobiera do wymiarów obrazu. Zwraca pusty tekst albo opis błędu.
String pokazObraz(PlikZMcu &plik) {
  InfoObrazu info;
  String blad = czytajInfo(plik, info);
  if (plik.bladPrzesylania) return "przesylanie";
  if (blad.length() > 0) return blad;
 
  bool bokiem = info.obrotExif % 2 == 1;  // po obróceniu szerokość i wysokość się zamienią
  uint32_t szerokosc = bokiem ? info.wysokosc : info.szerokosc;
  uint32_t wysokosc = bokiem ? info.szerokosc : info.wysokosc;
  int obrot = szerokosc >= wysokosc ? OBROT_POZIOMY : OBROT_PIONOWY;
  Serial.printf("%s %u x %u, %s\n", info.png ? "PNG" : "JPG", (unsigned)szerokosc,
                (unsigned)wysokosc, szerokosc >= wysokosc ? "poziomo" : "pionowo");
 
  ekran.setRotation((obrot + info.obrotExif) % 4);
  ekran.fillScreen((uint32_t)0x000000);
  naEkranieObraz = true;
 
  plik.seek(0);
  // Skala 0 oznacza dopasowanie do ekranu.
  bool ok = info.png
    ? ekran.drawPng(&plik, 0, 0, ekran.width(), ekran.height(), 0, 0, 0.0f, 0.0f, middle_center)
    : ekran.drawJpg(&plik, 0, 0, ekran.width(), ekran.height(), 0, 0, 0.0f, 0.0f, middle_center);
  if (plik.bladPrzesylania) return "przesylanie";
  return ok ? "" : "nie mozna odczytac";
}
 
// Czyści ekran po obrazie i wraca do poziomego układu z tekstem.
void przygotujEkranNaTekst() {
  if (!ekranDziala) return;
  ekran.setRotation(OBROT_POZIOMY);
  ekran.fillScreen((uint32_t)0x000000);
  naEkranieObraz = false;
}
 
void obsluzObraz() {
  int srednik = linia.indexOf(';', 6);
  long rozmiar = linia.substring(6).toInt();
  if (srednik < 0 || rozmiar <= 0) return;
  int ostatni = linia.lastIndexOf(';');
  String nazwa = linia.substring(srednik + 1, ostatni);
 
  // Przekłamaną zapowiedź pomijamy. MCU powtórzy ją po 3 sekundach.
  String tresc = linia.substring(6, ostatni);
  uint32_t suma = esp_rom_crc32_le(0, (const uint8_t *)tresc.c_str(), tresc.length());
  if (ostatni <= srednik || linia.substring(ostatni + 1) != String(suma, HEX)) return;
 
  saDane = false;
  if (!ekranDziala) {
    Serial2.println("BRAK_EKRANU");
    return;
  }
  Serial.println("Obraz: " + nazwa);
  unsigned long start = millis();
  static PlikZMcu plik(0);
  plik = PlikZMcu(rozmiar);
  String blad = pokazObraz(plik);
  if (blad.length() == 0) {
    Serial.printf("Gotowe po %lu ms\n", millis() - start);
    Serial2.println("OK");
    return;
  }
  przygotujEkranNaTekst();
  napisz(nazwa, 70, &fonts::FreeSans12pt7b, 0xFFFFFF);
  napisz("Blad: " + blad, 120, &fonts::FreeSans12pt7b, 0xFF0000);
  Serial.println("Blad: " + blad);
  Serial2.println("BLAD;" + blad);
}
 
void obsluzLinie() {
  if (linia.startsWith("OBRAZ;")) {
    obsluzObraz();
    return;
  }
  int srednik = linia.indexOf(';', 5);
  if (!linia.startsWith("DANE;") || srednik < 0) return;  // zakłócenia pomijamy
 
  if (naEkranieObraz) przygotujEkranNaTekst();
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
    ekran.setRotation(OBROT_POZIOMY);
    ekran.fillScreen((uint32_t)0x000000);
    ekran.setTextDatum(middle_center);
  }
  Serial.printf("Zolta plytka, sterownik %s, uruchomienie ekranu: %s\n",
                sterownikILI ? "ILI9341" : "ST7789", ekranDziala ? "OK" : "BLAD");
  pokazStan("Czekam na dane z MCU", 0xFFFF00);
 
  Serial2.setRxBufferSize(2 * ROZMIAR_BLOKU);
  Serial2.begin(PREDKOSC_UART, SERIAL_8N1, PIN_RX, PIN_TX);
  Serial2.setTimeout(300);
  Serial2.println("GOTOWA");  // MCU wyśle wtedy obraz od nowa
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
 