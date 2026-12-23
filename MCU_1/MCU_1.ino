// PROGRAM DLA MCU (NodeMCU ESP-32S).
// Zbiera dane i co sekundę wysyła je do żółtej płytki.
// Nie wymaga dodatkowych bibliotek. Płytka w Arduino IDE: "ESP32 Dev Module".
 
const int PIN_RX = 33;                 // z IO22 żółtej płytki
const int PIN_TX = 25;                 // do IO27 żółtej płytki
const unsigned long CO_ILE_MS = 1000;
 
unsigned long czasWysylki = 0;
bool bylaOdpowiedz = false;
 
// TU PÓŹNIEJ WSTAWISZ PRAWDZIWE DANE, np. odczyt czujnika.
// Na razie jest to licznik, który rośnie o 1.
String odczytajDane() {
  static unsigned long licznik = 0;
  licznik++;
  return String(licznik);
}
 
// Nazwa bez średnika i bez polskich znaków.
void wyslij(const String &nazwa, const String &wartosc) {
  Serial2.println("DANE;" + nazwa + ";" + wartosc);
  Serial.println("Wyslano: " + nazwa + " = " + wartosc);
}
 
void setup() {
  Serial.begin(115200);
  Serial2.begin(115200, SERIAL_8N1, PIN_RX, PIN_TX);
  Serial2.setTimeout(50);
  Serial.println("MCU dziala.");
}
 
void loop() {
  while (Serial2.available()) {
    String odpowiedz = Serial2.readStringUntil('\n');
    odpowiedz.trim();
    if (odpowiedz == "OK") {
      bylaOdpowiedz = true;
      Serial.println("  Zolta plytka: OK");
    } else if (odpowiedz == "BRAK_EKRANU") {
      bylaOdpowiedz = true;
      Serial.println("  Zolta plytka odbiera dane, ale nie wykryla ekranu.");
    }
  }
 
  if (millis() - czasWysylki >= CO_ILE_MS) {
    if (czasWysylki > 0 && !bylaOdpowiedz) {
      Serial.println("  Brak odpowiedzi z zoltej plytki, sprawdz przewody.");
    }
    czasWysylki = millis();
    bylaOdpowiedz = false;
    wyslij("Licznik", odczytajDane());
  }
}
 