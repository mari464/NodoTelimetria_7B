// ============================================================
// Fase 1 · Servidor CoAP en ESP32-C3 con sensor REAL (DHT11)
// Basado en el código del Prof. Saúl Isaí Soto Ortiz y en la
// versión de María (Token devuelto para aiocoap). Cambios:
//   - Reto: /sensor ya no simula; lee el DHT11 (GPIO 4).
//   - El DHT11 se lee cada 2 s en loop() y /sensor responde con
//     la última lectura válida: la respuesta CoAP sale al instante
//     (leer el DHT11 tarda ~25 ms y no admite más de 1 lectura/s).
//   - Si el sensor nunca ha dado una lectura válida, o la última
//     tiene más de 10 s, responde 5.03 Service Unavailable en vez
//     de inventar un dato.
//   - LED en GPIO 6, el mismo de la API REST y de AWS.
// Recursos: GET /sensor  y  POST /led (payload ON / OFF)
// Librerías: CoAP simple library (hirotakaster), DHT sensor library (Adafruit)
// ============================================================
#include <WiFi.h>
#include <WiFiUdp.h>
#include <coap-simple.h>
#include <DHT.h>

// ---- Red Wi-Fi de 2.4 GHz ----
const char* ssid     = "TU_SSID_WIFI";
const char* password = "TU_PASSWORD_WIFI";

// ---- Pines (ESP32-C3 SuperMini) ----
const int PIN_DHT = 4;          // DATA del DHT11
const int LED_PIN = 6;          // LED externo con resistencia de 220 ohm a GND
#define TIPO_DHT DHT11

const unsigned long CADA_LECTURA_MS = 2000;   // el DHT11 admite 1 lectura/s
const unsigned long LECTURA_VIEJA_MS = 10000; // más vieja que esto = sensor caído

DHT dht(PIN_DHT, TIPO_DHT);
WiFiUDP udp;
Coap coap(udp);

bool ledEncendido = false;
float ultimaTemp = NAN, ultimaHum = NAN;
unsigned long msUltimaLectura = 0;   // 0 = aún no hay lectura válida
unsigned long msProximaLectura = 0;

// Envía texto plano con el código indicado, devolviendo el Token.
void responder(CoapPacket &packet, IPAddress ip, int port,
               const char* texto, COAP_RESPONSE_CODE codigo = COAP_CONTENT) {
  coap.sendResponse(ip, port, packet.messageid,
                    texto, strlen(texto),
                    codigo, COAP_TEXT_PLAIN,
                    packet.token, packet.tokenlen);
}

// Lee el DHT11; solo guarda la lectura si es válida.
void leerDHT() {
  float t = dht.readTemperature();
  float h = dht.readHumidity();
  if (isnan(t) || isnan(h)) {
    Serial.println("[DHT] lectura fallida, se conserva la anterior");
    return;
  }
  ultimaTemp = t;
  ultimaHum = h;
  msUltimaLectura = millis();
}

bool lecturaVigente() {
  return msUltimaLectura != 0 && millis() - msUltimaLectura < LECTURA_VIEJA_MS;
}

// ---------------- /led ----------------
void callback_led(CoapPacket &packet, IPAddress ip, int port) {
  Serial.println("Petición CoAP recibida en /led");

  char p[packet.payloadlen + 1];
  memcpy(p, packet.payload, packet.payloadlen);
  p[packet.payloadlen] = '\0';
  String payloadStr(p);
  payloadStr.trim();

  Serial.print("Payload recibido: ");
  Serial.println(payloadStr);

  if (payloadStr.equalsIgnoreCase("ON")) {
    ledEncendido = true;
  } else if (payloadStr.equalsIgnoreCase("OFF")) {
    ledEncendido = false;
  } else {
    responder(packet, ip, port, "Usa ON u OFF", COAP_BAD_REQUEST);
    return;
  }
  digitalWrite(LED_PIN, ledEncendido ? HIGH : LOW);

  String r = "Estado: OK desde ESP32 CoAP Server (LED ";
  r += ledEncendido ? "ON)" : "OFF)";
  responder(packet, ip, port, r.c_str());
}

// ---------------- /sensor ----------------
void callback_sensor(CoapPacket &packet, IPAddress ip, int port) {
  if (!lecturaVigente()) {
    Serial.println("GET /sensor -> 5.03 (DHT11 sin lectura válida)");
    responder(packet, ip, port, "Sensor no disponible", COAP_SERVICE_UNAVAILABLE);
    return;
  }
  char respuesta[40];
  snprintf(respuesta, sizeof(respuesta), "Temp: %.1f C, Hum: %.0f %%", ultimaTemp, ultimaHum);

  Serial.print("GET /sensor -> ");
  Serial.println(respuesta);
  responder(packet, ip, port, respuesta);
}

void setup() {
  Serial.begin(115200);
  Serial.setTxTimeoutMs(0);   // no bloquear si el Monitor Serie está cerrado
  delay(1000);

  pinMode(LED_PIN, OUTPUT);
  digitalWrite(LED_PIN, LOW);
  dht.begin();

  WiFi.mode(WIFI_STA);
  WiFi.begin(ssid, password);
  Serial.printf("Conectando a \"%s\"", ssid);
  int intentos = 0;
  while (WiFi.status() != WL_CONNECTED) {
    delay(500);
    Serial.print(".");
    if (++intentos % 40 == 0) {          // cada 20 s explica el motivo
      wl_status_t st = WiFi.status();
      Serial.println();
      if (st == WL_NO_SSID_AVAIL)
        Serial.println("No encuentro esa red: ¿es de 5 GHz o el nombre está mal escrito?");
      else if (st == WL_CONNECT_FAILED)
        Serial.println("La red rechazó la conexión: revisa la contraseña.");
      else
        Serial.printf("Sigo intentando (estado %d)\n", st);
      WiFi.disconnect();
      WiFi.begin(ssid, password);
    }
  }

  Serial.println("\nConectado a la red");
  Serial.print("Dirección IP del Servidor CoAP: ");
  Serial.println(WiFi.localIP());

  coap.server(callback_led, "led");
  coap.server(callback_sensor, "sensor");
  coap.start();   // puerto UDP 5683
  Serial.println("Servidor CoAP escuchando en el puerto 5683 (sensor: DHT11 real)");
}

void loop() {
  coap.loop();    // nada de delay() aquí

  if (millis() >= msProximaLectura) {
    msProximaLectura = millis() + CADA_LECTURA_MS;
    leerDHT();
  }
}
