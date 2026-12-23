// PROGRAM DLA MCU (NodeMCU ESP-32S).
// Tworzy sieć Wi-Fi ze stroną, na której wybiera się obraz z telefonu
// lub komputera. Odebrany obraz wysyła przewodami do żółtej płytki.
// Nie wymaga dodatkowych bibliotek. Płytka w Arduino IDE: "ESP32 Dev Module".
//
// 1. Połącz telefon lub komputer z siecią MCU-OBRAZY (hasło: obrazy123).
// 2. Otwórz w przeglądarce http://192.168.4.1

#include <WiFi.h>
#include <WebServer.h>
#include <LittleFS.h>
#include <esp_rom_crc.h>

const char *NAZWA_SIECI = "MCU-OBRAZY";
const char *HASLO_SIECI = "obrazy123";       // co najmniej 8 znaków

// Jeśli MCU ma dołączyć do domowej sieci, wpisz tu jej nazwę i hasło.
// Adres strony pojawi się wtedy w Monitorze portu.
const char *DOMOWA_SIEC = "";
const char *DOMOWE_HASLO = "";

const int PIN_RX = 33;                       // z IO22 żółtej płytki
const int PIN_TX = 25;                       // do IO27 żółtej płytki
const unsigned long LIMIT_ODPOWIEDZI_MS = 3000;
const unsigned long PREDKOSC_UART = 460800;  // taka sama musi być w żółtej płytce
const uint32_t ROZMIAR_BLOKU = 1024;         // taki sam musi być w żółtej płytce

const char *PLIK_OBRAZU = "/obraz";          // ostatni obraz, zostaje po wyłączeniu
const char *PLIK_ODBIERANY = "/nowy";        // obraz w trakcie odbierania z Wi-Fi

WebServer serwer(80);
String adres;                 // adres strony, np. 192.168.4.1
String stan = "Gotowe.";      // komunikat dla strony
File odbierany;
bool odbiorUdany = false;
bool jestNowyObraz = false;

File plik;                    // obraz, który właśnie wysyłamy
bool trwaWysylanie = false;
bool wyslijPonownie = true;
unsigned long czasOstatniejOdpowiedzi = 0;
unsigned long czasTekstu = 0;
String linia;

// ---------- Żółta płytka (przewody) ----------

// Pokazuje na ekranie obraz z pamięci MCU.
// Żółta płytka sama dobiera obrót i wielkość.
bool wyslijObraz(const String &nazwa) {
  plik.close();
  if (!LittleFS.exists(nazwa)) return false;
  plik = LittleFS.open(nazwa, "r");
  trwaWysylanie = plik && plik.size() > 0;
  if (!trwaWysylanie) return false;
  String tresc = String(plik.size()) + ";" + nazwa;
  uint32_t suma = esp_rom_crc32_le(0, (const uint8_t *)tresc.c_str(), tresc.length());
  Serial2.println("OBRAZ;" + tresc + ";" + String(suma, HEX));
  Serial.printf("Wysylam obraz na wyswietlacz (%u B)\n", (unsigned)plik.size());
  czasOstatniejOdpowiedzi = millis();
  return true;
}

// Pokazuje na ekranie tekst. Nazwa bez średnika i bez polskich znaków.
void wyslij(const String &nazwa, const String &wartosc) {
  if (trwaWysylanie) return;  // tekst wszedłby w środek obrazu
  Serial2.println("DANE;" + nazwa + ";" + wartosc);
}

// Żółta płytka prosi o kawałek pliku: CZYTAJ;poczatek;dlugosc
void wyslijBlok() {
  static uint8_t blok[ROZMIAR_BLOKU + 4];
  uint32_t poczatek = linia.substring(7).toInt();
  uint32_t dlugosc = linia.substring(linia.lastIndexOf(';') + 1).toInt();
  if (!trwaWysylanie || dlugosc == 0 || dlugosc > ROZMIAR_BLOKU) return;
  if (!plik.seek(poczatek) || plik.read(blok, dlugosc) != dlugosc) return;
  uint32_t crc = esp_rom_crc32_le(poczatek, blok, dlugosc);
  memcpy(blok + dlugosc, &crc, 4);
  Serial2.write(blok, dlugosc + 4);
}

void zakonczWysylanie(const String &nowyStan) {
  if (!trwaWysylanie) return;
  trwaWysylanie = false;
  stan = nowyStan;
  Serial.println("Wyswietlacz: " + linia);
}

void obsluzLinie() {
  if (linia.startsWith("CZYTAJ;")) {
    wyslijBlok();
  } else if (linia == "GOTOWA" || linia == "BLAD;przesylanie") {
    trwaWysylanie = false;
    wyslijPonownie = true;
  } else if (linia == "OK") {
    zakonczWysylanie("Obraz jest na wyświetlaczu.");
  } else if (linia == "BRAK_EKRANU") {
    zakonczWysylanie("Żółta płytka nie wykryła swojego ekranu.");
  } else if (linia.startsWith("BLAD;")) {
    zakonczWysylanie("Wyświetlacz nie pokazał obrazu: " + linia.substring(5));
  } else {
    return;
  }
  czasOstatniejOdpowiedzi = millis();
}

void odbierzZWyswietlacza() {
  while (Serial2.available()) {
    char znak = Serial2.read();
    if (znak == '\n') {
      linia.trim();
      obsluzLinie();
      linia = "";
    } else if (linia.length() < 80) {
      linia += znak;
    }
  }
}

// ---------- Strona WWW (Wi-Fi) ----------

// Strona, którą MCU pokazuje w przeglądarce.
// Przeglądarka zmniejsza obraz do wielkości ekranu, zanim go wyśle,
// dlatego działają też duże zdjęcia z telefonu.

const char STRONA[] PROGMEM = R"HTML(<!DOCTYPE html>
<html lang="pl">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>Obraz na wyświetlacz</title>
<style>
  body { font: 18px system-ui, sans-serif; max-width: 420px; margin: 0 auto; padding: 24px 16px;
         background: #14181d; color: #eef1f4; }
  h1 { font-size: 24px; margin: 0 0 20px; }
  label, button { display: block; width: 100%; box-sizing: border-box; padding: 14px; border: 0;
                  border-radius: 8px; font: inherit; text-align: center; cursor: pointer; }
  label { background: #2b333c; }
  label:focus-within { outline: 2px solid #ffd23f; }
  input { position: absolute; opacity: 0; width: 1px; }
  button { background: #ffd23f; color: #14181d; font-weight: 600; }
  button:disabled { opacity: .4; cursor: default; }
  canvas { display: block; margin: 16px auto; max-width: 100%; }
</style>
</head>
<body>
<h1>Obraz na wyświetlacz</h1>
<label>Wybierz obraz<input type="file" id="wybor" accept="image/*"></label>
<canvas id="podglad" width="0" height="0"></canvas>
<button id="wyslij" disabled>Wyślij</button>
<p id="stan" role="status"></p>
<script>
const wybor = document.getElementById('wybor');
const podglad = document.getElementById('podglad');
const przycisk = document.getElementById('wyslij');
const stan = document.getElementById('stan');
let png = false;

wybor.onchange = () => {
  const plik = wybor.files[0];
  if (!plik) return;
  przycisk.disabled = true;
  stan.textContent = '';
  const obraz = new Image();
  obraz.onload = () => {
    // Ekran ma 320 x 240, a obraz pionowy trafia na niego jako 240 x 320.
    const w = obraz.naturalWidth || 320, h = obraz.naturalHeight || 240;
    const skala = Math.min(1, 320 / Math.max(w, h), 240 / Math.min(w, h));
    podglad.width = Math.max(1, Math.round(w * skala));
    podglad.height = Math.max(1, Math.round(h * skala));
    const rysunek = podglad.getContext('2d');
    rysunek.fillRect(0, 0, podglad.width, podglad.height);  // czarne tło pod przezroczyste PNG
    rysunek.imageSmoothingQuality = 'high';
    rysunek.drawImage(obraz, 0, 0, podglad.width, podglad.height);
    URL.revokeObjectURL(obraz.src);
    png = plik.type === 'image/png';
    przycisk.disabled = false;
  };
  obraz.onerror = () => { stan.textContent = 'Przeglądarka nie umie otworzyć tego pliku.'; };
  obraz.src = URL.createObjectURL(plik);
};

const naPlik = (typ) => new Promise((gotowe) => podglad.toBlob(gotowe, typ, 0.9));
const czekaj = (ms) => new Promise((gotowe) => setTimeout(gotowe, ms));

przycisk.onclick = async () => {
  przycisk.disabled = true;
  stan.textContent = 'Wysyłam do MCU...';
  try {
    // PNG zostaje PNG, chyba że jest duży: wtedy JPG dotrze do ekranu szybciej.
    let plik = png ? await naPlik('image/png') : null;
    if (!plik || plik.size > 40000) plik = await naPlik('image/jpeg');
    const dane = new FormData();
    dane.append('plik', plik, 'obraz');
    const odpowiedz = await fetch('/obraz', { method: 'POST', body: dane });
    stan.textContent = await odpowiedz.text();
    for (let i = 0; odpowiedz.ok && i < 30 && stan.textContent.startsWith('Wysyłam'); i++) {
      await czekaj(700);
      stan.textContent = await (await fetch('/stan')).text();
    }
  } catch (blad) {
    stan.textContent = 'Brak połączenia z MCU. Sprawdź, czy jesteś w jego sieci Wi-Fi.';
  }
  przycisk.disabled = false;
};
</script>
</body>
</html>)HTML";

// Wywoływana wiele razy w trakcie odbierania pliku ze strony.
void odbierzPlik() {
  HTTPUpload &paczka = serwer.upload();
  if (paczka.status == UPLOAD_FILE_START) {
    jestNowyObraz = false;
    odbierany = LittleFS.open(PLIK_ODBIERANY, "w");
    odbiorUdany = (bool)odbierany;
  } else if (paczka.status == UPLOAD_FILE_WRITE) {
    if (odbiorUdany && odbierany.write(paczka.buf, paczka.currentSize) != paczka.currentSize) {
      odbiorUdany = false;  // brak miejsca
    }
    odbierzZWyswietlacza();  // poprzedni obraz może się jeszcze rysować
  } else if (paczka.status == UPLOAD_FILE_END) {
    odbierany.close();
    odbiorUdany = odbiorUdany && paczka.totalSize > 0;
  } else {
    odbierany.close();
    odbiorUdany = false;  // przerwane połączenie
  }
}

void zakonczOdbior() {
  if (!odbiorUdany) {
    serwer.send(500, "text/plain; charset=utf-8", "MCU nie zapisał pliku.");
    return;
  }
  odbiorUdany = false;
  jestNowyObraz = true;
  stan = "Wysyłam na wyświetlacz...";
  Serial.println("Odebrano obraz przez Wi-Fi.");
  serwer.send(200, "text/plain; charset=utf-8", stan);
}

void uruchomSiec() {
  if (strlen(DOMOWA_SIEC) > 0) {
    WiFi.begin(DOMOWA_SIEC, DOMOWE_HASLO);
    Serial.println("Lacze z domowa siecia...");
    if (WiFi.waitForConnectResult(20000) == WL_CONNECTED) {
      adres = WiFi.localIP().toString();
      Serial.println("Polaczono. Strona: http://" + adres);
      return;
    }
    Serial.println("Nie udalo sie, tworze wlasna siec.");
    WiFi.disconnect();
  }
  WiFi.mode(WIFI_AP);
  bool ok = WiFi.softAP(NAZWA_SIECI, HASLO_SIECI);
  adres = WiFi.softAPIP().toString();
  Serial.printf("Siec %s: %s. Strona: http://%s\n", NAZWA_SIECI, ok ? "OK" : "BLAD", adres.c_str());
}

void uruchomStrone() {
  serwer.on("/", HTTP_GET, []() { serwer.send_P(200, "text/html; charset=utf-8", STRONA); });
  serwer.on("/stan", HTTP_GET, []() { serwer.send(200, "text/plain; charset=utf-8", stan); });
  serwer.on("/obraz", HTTP_POST, zakonczOdbior, odbierzPlik);
  serwer.begin();
}

// ---------- Program główny ----------

void setup() {
  Serial.begin(115200);
  Serial2.begin(PREDKOSC_UART, SERIAL_8N1, PIN_RX, PIN_TX);
  Serial.println("MCU dziala. Pierwszy start moze potrwac kilkanascie sekund.");
  if (!LittleFS.begin(true)) Serial.println("Blad pamieci na obrazy.");  // true = przygotuj pamięć
  uruchomSiec();
  uruchomStrone();
}

void loop() {
  odbierzZWyswietlacza();
  serwer.handleClient();

  if (trwaWysylanie) {
    if (millis() - czasOstatniejOdpowiedzi > LIMIT_ODPOWIEDZI_MS) {
      Serial.println("Brak odpowiedzi z zoltej plytki, sprawdz przewody.");
      stan = "Wyświetlacz nie odpowiada. Sprawdź przewody i zasilanie żółtej płytki.";
      trwaWysylanie = false;
      wyslijPonownie = true;
    }
    return;
  }

  // Pliki podmieniamy dopiero wtedy, gdy wyświetlacz skończył czytać poprzedni.
  if (jestNowyObraz) {
    jestNowyObraz = false;
    plik.close();
    LittleFS.remove(PLIK_OBRAZU);
    LittleFS.rename(PLIK_ODBIERANY, PLIK_OBRAZU);
    wyslijPonownie = true;
  }

  if (wyslijPonownie) {
    if (wyslijObraz(PLIK_OBRAZU)) {
      wyslijPonownie = false;
    } else if (millis() - czasTekstu >= 1000) {
      // Nie ma jeszcze żadnego obrazu, więc podpowiadamy adres strony.
      czasTekstu = millis();
      wyslij("Otworz strone", adres);
    }
  }
}
