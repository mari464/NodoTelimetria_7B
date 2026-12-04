// ============================================================
// RETO 2 - Nodo de la red de 3 mesas, protegido con token
//          (API REST en ESP32 - Tema 4.3)
//
// Es el sketch del Reto 1 mas una cosa: todas las rutas de la
// API exigen el encabezado  X-API-Key: <API_KEY>.
// Sin token o con token invalido la ESP32 responde 401.
// Solo GET /api (el indice) queda abierto, para que un cliente
// pueda comprobar que la placa esta viva antes de autenticarse.
//
// Carga este sketch en las 3 placas cambiando NOMBRE_NODO
// (esp32-mesa-01, -02, -03). API_KEY puede ser la misma o
// distinta en cada una; el tablero guarda una por nodo.
//
// ---- Lo que viene del Reto 1 ----
// RETO 1 - Alarma automatica con umbrales que sobreviven
//          al reinicio
//
// Se construye SOBRE la API de la practica (mismos sensores,
// mismos endpoints, mismo JSON) y agrega:
//   GET  /api/umbrales   -> umbrales actuales (leidos de NVS)
//   POST /api/umbrales   -> {"temp_max":30,"humedad_min":40,"luz_min":20}
//                           se guardan en NVS (Preferences) y
//                           siguen ahi despues de reiniciar.
//   GET  /api/eventos    -> lista de eventos de alarma
//   DELETE /api/eventos  -> borra la lista de eventos
//
// La ESP32 vigila sola los sensores cada 2 s. Si una lectura
// cruza un umbral, enciende el BUZZER/RELE (PIN_ALARMA) y
// registra el evento. Se apaga solo cuando la lectura vuelve a
// rango CON HISTERESIS, para que no parpadee con el ruido.
//
//   Temperatura: se activa en t >= temp_max
//                se apaga  en t <= temp_max - 2.0 C
//   Humedad:     se activa en h <= humedad_min
//                se apaga  en h >= humedad_min + 5.0 %
//   Luz:         se activa en luz <= luz_min
//                se apaga  en luz >= luz_min + 5 %
// ============================================================

#include <WiFi.h>
#include <WebServer.h>
#include <DHT.h>
#include <ArduinoJson.h>   // 7.x
#include <Preferences.h>   // NVS: memoria no volatil de la ESP32
#include <ESPmDNS.h>       // Nombre fijo en la red: <NOMBRE_NODO>.local

// --- Credenciales y nombre del nodo --------------------------
const char* ssid        = "TU_SSID_WIFI";
const char* password    = "TU_PASSWORD_WIFI";
const char* NOMBRE_NODO = "esp32-mesa-01";

// --- Token de la API (Reto 2) --------------------------------
// Cambialo por una clave tuya. El cliente debe mandarla en el
// encabezado X-API-Key de cada peticion.
const char* API_KEY = "iot-mesa01-2026";

// --- Pines: se eligen solos segun la placa que compilas ------
// El mismo sketch sirve para la ESP32-C3 SuperMini y para la
// Heltec WiFi LoRa 32 V3 (ESP32-S3). Solo cambia el pin del LDR.
#if defined(CONFIG_IDF_TARGET_ESP32S3)
// Heltec WiFi LoRa 32 V3 (ESP32-S3). La placa ya usa:
//   OLED 17/18/21, Vext 36, LED blanco 35, boton PRG 0,
//   radio LoRa SX1262 en 8..14, bateria 1 y 37.
// Se evitan tambien los pines de arranque 0, 3, 45 y 46.
// GPIO 4..7 estan libres en el conector y son ADC1.
#define PIN_DHT    4      // Datos del DHT11
#define PIN_LDR    5      // DO del modulo LDR (GPIO 3 es de arranque en el S3)
#define PLACA      "Heltec WiFi LoRa 32 V3 (ESP32-S3)"
#else
// ESP32-C3 SuperMini.
// El C3 solo tiene GPIO 0..21 (no existen 15 ni 34 de la ESP32
// clasica). Se evitan los pines de arranque 2, 8 y 9, y los
// 12..17 de la memoria flash. El LDR va en GPIO 3 porque es
// ADC1: el ADC2 (GPIO 5) no es confiable con el Wi-Fi activo.
#define PIN_DHT    4      // Datos del DHT11
#define PIN_LDR    3      // DO del modulo LDR (o AO / divisor)
#define PLACA      "ESP32-C3"
#endif

// --- Tipo de sensor de luz -----------------------------------
// 1 = modulo LDR de 3 pines (DO, GND, VCC) con comparador LM393.
//     Solo dice "hay luz / no hay luz" segun el potenciometro
//     azul, asi que luz_pct vale 100 (luz) o 0 (oscuro).
// 0 = LDR suelto con divisor de 10 kOhm, o modulo de 4 pines
//     usando su pin AO: luz_pct va de 0 a 100.
#define LDR_DIGITAL 1
// Nivel de DO cuando HAY luz. Depende del modulo: en este, con
// el DO-LED encendido por la luz, DO esta en HIGH. Si al tapar el
// LDR luz_pct sube a 100 en vez de bajar a 0, cambialo a LOW.
#define LDR_DO_CON_LUZ HIGH
#define PIN_LED    6      // LED externo de POST /api/led
#define PIN_ALARMA 7      // Buzzer ACTIVO o modulo rele

// --- Sensores conectados en ESTA placa (Reto 2) --------------
// Cambia estas 3 lineas en cada placa segun lo que le conectaste.
//   Nodo 1 (Heltec V3): CON_DHT 1, TIPO_DHT DHT11, CON_LDR 0
//   (si usas el DHT22 en alguna placa, pon TIPO_DHT DHT22)
//   Nodo 2 (Heltec V3): CON_DHT 1, TIPO_DHT DHT11, CON_LDR 0
//   Nodo 3 (ESP32-C3):  CON_DHT 1, TIPO_DHT DHT11, CON_LDR 1
// Sin LDR, luz_pct se reporta como null (el tablero muestra "-").
// Si alguna placa se queda sin DHT (CON_DHT 0), la temperatura
// sale del sensor INTERNO del chip (unos grados arriba del
// ambiente) y la humedad se reporta como null.
#define CON_DHT    1
#define TIPO_DHT   DHT11  // DHT11 o DHT22
#define CON_LDR    0

// Muchos modulos de rele se activan con LOW. Si el tuyo es asi,
// cambia ALARMA_ON a LOW y ALARMA_OFF a HIGH.
#define ALARMA_ON  HIGH
#define ALARMA_OFF LOW

// --- Histeresis (margen para apagar la alarma) ---------------
const float HIST_TEMP = 2.0;  // C
const float HIST_HUM  = 5.0;  // %  (el DHT11 tiene +-5 % de error)
const int   HIST_LUZ  = 5;    // %

// --- Valores por defecto (solo la primera vez, NVS vacia) ----
const float DEF_TEMP_MAX = 30.0;
const float DEF_HUM_MIN  = 40.0;
const int   DEF_LUZ_MIN  = 20;

DHT dht(PIN_DHT, TIPO_DHT);
WebServer server(80);
Preferences prefs;

// --- Estado de sensores (igual que la practica) --------------
float temperatura = 0, humedad = 0;
int   luzPct = 0;
bool  ledEncendido = false;
bool  hayLectura = false;   // true tras la primera lectura valida

// --- Historial (igual que la practica) -----------------------
struct Lectura { float t, h; int luz; unsigned long seg; };
Lectura historial[10];
int histTotal = 0;

// --- Umbrales (se cargan de NVS en setup) --------------------
float umbralTempMax;
float umbralHumMin;
int   umbralLuzMin;

// --- Estado de cada alarma (independientes) ------------------
bool alarmaTemp = false, alarmaHum = false, alarmaLuz = false;
bool actuadorEncendido = false;

// --- Registro de eventos: bufer circular en RAM --------------
#define MAX_EVENTOS 30
struct Evento {
  const char* umbral;   // "temp_max", "humedad_min", "luz_min"
  bool  activada;       // true = alarma ON, false = vuelve a rango
  float valor;          // lectura que provoco el evento
  float limite;         // umbral configurado en ese momento
  unsigned long seg;    // uptime_s del momento
};
Evento eventos[MAX_EVENTOS];
int eventosInicio = 0;        // indice del evento mas antiguo
int eventosTotal  = 0;        // cuantos hay (max MAX_EVENTOS)
unsigned long eventosNumero = 0;  // contador global (id)

// ============================================================
// NVS: cargar y guardar umbrales
// ============================================================
void cargarUmbrales() {
  prefs.begin("umbrales", true);  // true = solo lectura
  umbralTempMax = prefs.getFloat("temp_max", DEF_TEMP_MAX);
  umbralHumMin  = prefs.getFloat("hum_min",  DEF_HUM_MIN);
  umbralLuzMin  = prefs.getInt  ("luz_min",  DEF_LUZ_MIN);
  prefs.end();
}

void guardarUmbrales() {
  prefs.begin("umbrales", false); // false = lectura/escritura
  prefs.putFloat("temp_max", umbralTempMax);
  prefs.putFloat("hum_min",  umbralHumMin);
  prefs.putInt  ("luz_min",  umbralLuzMin);
  prefs.end();
}

void imprimirUmbrales(const char* origen) {
  Serial.printf("[UMBRALES %s] temp_max=%.1f C  humedad_min=%.1f %%  "
                "luz_min=%d %%\n",
                origen, umbralTempMax, umbralHumMin, umbralLuzMin);
}

// ============================================================
// Sensores (igual que la practica)
// ============================================================
bool leerSensores() {
#if CON_DHT
  float t = dht.readTemperature();
  float h = dht.readHumidity();
  if (isnan(t) || isnan(h)) return false;
#else
  float t = temperatureRead();   // sensor interno del chip
  float h = NAN;                 // sin DHT no hay humedad
#endif
  temperatura = t;
  humedad = h;
#if !CON_LDR
  luzPct = -1;                   // sin LDR: se reporta null
#elif LDR_DIGITAL
  // El comparador ya decide luz / oscuro segun el potenciometro.
  luzPct = (digitalRead(PIN_LDR) == LDR_DO_CON_LUZ) ? 100 : 0;
#else
  luzPct = map(analogRead(PIN_LDR), 0, 4095, 0, 100);
#endif
  hayLectura = true;
  return true;
}

// Escribe un valor o null si el sensor no esta conectado
void ponerHumedad(JsonObject o, float h) { if (isnan(h)) o["humedad_pct"] = nullptr; else o["humedad_pct"] = h; }
void ponerLuz(JsonObject o, int l)       { if (l < 0) o["luz_pct"] = nullptr; else o["luz_pct"] = l; }

const char* fuenteTemperatura() {
#if CON_DHT
  return TIPO_DHT == DHT22 ? "DHT22" : "DHT11";
#else
  return "interna del chip";
#endif
}

// ============================================================
// Eventos
// ============================================================
void registrarEvento(const char* umbral, bool activada,
                     float valor, float limite) {
  int pos;
  if (eventosTotal < MAX_EVENTOS) {
    pos = (eventosInicio + eventosTotal) % MAX_EVENTOS;
    eventosTotal++;
  } else {                       // lleno: se pisa el mas antiguo
    pos = eventosInicio;
    eventosInicio = (eventosInicio + 1) % MAX_EVENTOS;
  }
  eventos[pos] = { umbral, activada, valor, limite, millis() / 1000 };
  eventosNumero++;
  Serial.printf("[EVENTO #%lu] %s %s  valor=%.1f  umbral=%.1f  "
                "uptime_s=%lu\n",
                eventosNumero, umbral,
                activada ? "ALARMA ACTIVADA" : "vuelve a rango",
                valor, limite, millis() / 1000);
}

// ============================================================
// evaluarAlarmas(): el corazon del reto. Usa la ULTIMA lectura
// valida y aplica histeresis a cada umbral por separado.
// ============================================================
void evaluarAlarmas() {
  if (!hayLectura) return;

  // --- Temperatura maxima ---
  if (!alarmaTemp && temperatura >= umbralTempMax) {
    alarmaTemp = true;
    registrarEvento("temp_max", true, temperatura, umbralTempMax);
  } else if (alarmaTemp && temperatura <= umbralTempMax - HIST_TEMP) {
    alarmaTemp = false;
    registrarEvento("temp_max", false, temperatura, umbralTempMax);
  }

  // --- Humedad minima ---
  // (con humedad NaN o luz -1 ninguna comparacion es verdadera,
  //  asi que un sensor ausente nunca dispara la alarma)
  if (!alarmaHum && !isnan(humedad) && humedad <= umbralHumMin) {
    alarmaHum = true;
    registrarEvento("humedad_min", true, humedad, umbralHumMin);
  } else if (alarmaHum && humedad >= umbralHumMin + HIST_HUM) {
    alarmaHum = false;
    registrarEvento("humedad_min", false, humedad, umbralHumMin);
  }

  // --- Luz minima ---
  if (!alarmaLuz && luzPct >= 0 && luzPct <= umbralLuzMin) {
    alarmaLuz = true;
    registrarEvento("luz_min", true, luzPct, umbralLuzMin);
  } else if (alarmaLuz && luzPct >= umbralLuzMin + HIST_LUZ) {
    alarmaLuz = false;
    registrarEvento("luz_min", false, luzPct, umbralLuzMin);
  }

  // El actuador suena si CUALQUIER alarma esta activa
  bool debeSonar = alarmaTemp || alarmaHum || alarmaLuz;
  if (debeSonar != actuadorEncendido) {
    actuadorEncendido = debeSonar;
    digitalWrite(PIN_ALARMA, actuadorEncendido ? ALARMA_ON : ALARMA_OFF);
    Serial.printf("[ACTUADOR] %s\n", actuadorEncendido ? "ENCENDIDO" : "APAGADO");
  }
}

// ============================================================
// Respuestas JSON
// ============================================================
void enviarJSON(int codigo, JsonDocument& doc) {
  String cuerpo;
  serializeJson(doc, cuerpo);
  server.send(codigo, "application/json", cuerpo);
}

void enviarError(int codigo, const char* mensaje) {
  JsonDocument e;
  e["error"] = mensaje;
  enviarJSON(codigo, e);
}

// ============================================================
// RETO 2: autenticacion con X-API-Key
// ============================================================
bool autorizado() {
  if (!server.hasHeader("X-API-Key")) {
    Serial.printf("401 %s (sin token)\n", server.uri().c_str());
    enviarError(401, "falta el encabezado X-API-Key");
    return false;
  }
  if (server.header("X-API-Key") != API_KEY) {
    Serial.printf("401 %s (token invalido)\n", server.uri().c_str());
    enviarError(401, "X-API-Key invalida");
    return false;
  }
  return true;
}

// Envuelve un handler: primero revisa el token y solo si es
// valido ejecuta la ruta. Asi no hay que repetir el if en cada
// handler y ninguna ruta se queda sin proteger por olvido.
WebServer::THandlerFunction proteger(WebServer::THandlerFunction handler) {
  return [handler]() { if (autorizado()) handler(); };
}

void agregarEstadoAlarma(JsonDocument& doc) {
  JsonObject a = doc["alarma"].to<JsonObject>();
  a["actuador"]    = actuadorEncendido;
  a["temp_max"]    = alarmaTemp;
  a["humedad_min"] = alarmaHum;
  a["luz_min"]     = alarmaLuz;
}

// ============================================================
// Handlers de la practica original
// ============================================================
void handleSensores() {
  Serial.println("GET /api/sensores");
  if (!leerSensores()) { enviarError(503, "sensor no disponible, intenta de nuevo"); return; }
  evaluarAlarmas();  // lectura nueva: tambien se vigila
  JsonDocument doc;
  doc["dispositivo"]   = NOMBRE_NODO;
  doc["temperatura_c"] = temperatura;
  doc["temp_fuente"]   = fuenteTemperatura();
  ponerHumedad(doc.as<JsonObject>(), humedad);
  ponerLuz(doc.as<JsonObject>(), luzPct);
  doc["led"]           = ledEncendido;
  doc["uptime_s"]      = millis() / 1000;
  agregarEstadoAlarma(doc);
  enviarJSON(200, doc);
}

void handleIndice() {
  JsonDocument doc;
  doc["api"]         = "API REST de sensores - ESP32";
  doc["version"]     = "1.2-reto2";
  doc["autenticacion"] = "encabezado X-API-Key (401 si falta o es invalida)";
  doc["dispositivo"] = NOMBRE_NODO;
  JsonArray rutas = doc["endpoints"].to<JsonArray>();
  rutas.add("GET /api/estado");
  rutas.add("GET /api/sensores");
  rutas.add("GET /api/sensores/temperatura");
  rutas.add("GET /api/historial");
  rutas.add("POST /api/led  {\"led\":true}");
  rutas.add("GET /api/umbrales");
  rutas.add("POST /api/umbrales  {\"temp_max\":30,\"humedad_min\":40,\"luz_min\":20}");
  rutas.add("GET /api/eventos");
  rutas.add("DELETE /api/eventos");
  enviarJSON(200, doc);
}

void handleEstado() {
  JsonDocument doc;
  doc["dispositivo"] = NOMBRE_NODO;
  doc["ip"]          = WiFi.localIP().toString();
  doc["placa"]       = PLACA;
  doc["rssi_dbm"]    = WiFi.RSSI();
  doc["heap_libre"]  = ESP.getFreeHeap();
  doc["uptime_s"]    = millis() / 1000;
  doc["reinicio"]    = (int)esp_reset_reason();  // util para evidencia
  agregarEstadoAlarma(doc);
  enviarJSON(200, doc);
}

void handleTemperatura() {
  if (!leerSensores()) { enviarError(503, "sensor no disponible"); return; }
  evaluarAlarmas();
  JsonDocument doc;
  doc["temperatura_c"] = temperatura;
  enviarJSON(200, doc);
}

void handleHistorial() {
  JsonDocument doc;
  JsonArray arr = doc["historial"].to<JsonArray>();
  for (int i = 10 - histTotal; i < 10; i++) {  // solo posiciones validas
    JsonObject o = arr.add<JsonObject>();
    o["temperatura_c"] = historial[i].t;
    ponerHumedad(o, historial[i].h);
    ponerLuz(o, historial[i].luz);
    o["uptime_s"]      = historial[i].seg;
  }
  enviarJSON(200, doc);
}

void handleLed() {
  Serial.println("POST /api/led");
  if (!server.hasArg("plain")) { enviarError(400, "se esperaba JSON {\"led\":true}"); return; }
  JsonDocument doc;
  if (deserializeJson(doc, server.arg("plain"))) { enviarError(400, "JSON invalido"); return; }
  if (!doc["led"].is<bool>()) { enviarError(400, "falta el campo led (true/false)"); return; }
  ledEncendido = doc["led"];
  digitalWrite(PIN_LED, ledEncendido ? HIGH : LOW);
  JsonDocument r; r["led"] = ledEncendido;
  enviarJSON(200, r);
}

// ============================================================
// RETO 1: GET /api/umbrales
// ============================================================
void responderUmbrales(int codigo, bool guardado) {
  JsonDocument doc;
  doc["dispositivo"] = NOMBRE_NODO;
  doc["temp_max"]    = umbralTempMax;
  doc["humedad_min"] = umbralHumMin;
  doc["luz_min"]     = umbralLuzMin;
  JsonObject hist = doc["histeresis"].to<JsonObject>();
  hist["temp_c"]      = HIST_TEMP;
  hist["humedad_pct"] = HIST_HUM;
  hist["luz_pct"]     = HIST_LUZ;
  doc["almacenamiento"] = "NVS";
  if (guardado) doc["guardado"] = true;
  doc["uptime_s"] = millis() / 1000;
  enviarJSON(codigo, doc);
}

void handleGetUmbrales() {
  Serial.println("GET /api/umbrales");
  responderUmbrales(200, false);
}

// ============================================================
// RETO 1: POST /api/umbrales
// Acepta uno, dos o los tres campos. Valida TODO antes de
// cambiar algo: si un campo esta mal, no se guarda ninguno.
// ============================================================
void handlePostUmbrales() {
  Serial.println("POST /api/umbrales");
  if (!server.hasArg("plain")) {
    enviarError(400, "se esperaba JSON {\"temp_max\":30,\"humedad_min\":40,\"luz_min\":20}");
    return;
  }
  JsonDocument doc;
  if (deserializeJson(doc, server.arg("plain"))) { enviarError(400, "JSON invalido"); return; }
  if (!doc.is<JsonObject>()) { enviarError(400, "se esperaba un objeto JSON"); return; }

  bool hayTemp = !doc["temp_max"].isNull();
  bool hayHum  = !doc["humedad_min"].isNull();
  bool hayLuz  = !doc["luz_min"].isNull();
  if (!hayTemp && !hayHum && !hayLuz) {
    enviarError(400, "incluye al menos uno: temp_max, humedad_min, luz_min");
    return;
  }

  // Tipos: deben ser numeros (int o float). "30" como texto no vale.
  if (hayTemp && !doc["temp_max"].is<float>())    { enviarError(400, "temp_max debe ser numero"); return; }
  if (hayHum  && !doc["humedad_min"].is<float>()) { enviarError(400, "humedad_min debe ser numero"); return; }
  if (hayLuz  && !doc["luz_min"].is<float>())     { enviarError(400, "luz_min debe ser numero"); return; }

  float nuevaTemp = hayTemp ? doc["temp_max"].as<float>()    : umbralTempMax;
  float nuevaHum  = hayHum  ? doc["humedad_min"].as<float>() : umbralHumMin;
  int   nuevaLuz  = hayLuz  ? (int)lroundf(doc["luz_min"].as<float>()) : umbralLuzMin;

  // Rangos razonables (el DHT11 mide 0-50 C y 20-90 %)
  if (nuevaTemp < -40 || nuevaTemp > 80) { enviarError(400, "temp_max fuera de rango (-40 a 80)"); return; }
  if (nuevaHum  < 0   || nuevaHum  > 100) { enviarError(400, "humedad_min fuera de rango (0 a 100)"); return; }
  if (nuevaLuz  < 0   || nuevaLuz  > 100) { enviarError(400, "luz_min fuera de rango (0 a 100)"); return; }

  umbralTempMax = nuevaTemp;
  umbralHumMin  = nuevaHum;
  umbralLuzMin  = nuevaLuz;
  guardarUmbrales();             // -> NVS, sobrevive al reinicio
  imprimirUmbrales("guardados en NVS");

  // Con umbrales nuevos se re-evalua de inmediato: una alarma
  // activa puede apagarse (o encenderse) con el nuevo limite.
  // Se reinicia el estado para no arrastrar histeresis vieja.
  if (alarmaTemp && hayTemp && temperatura < umbralTempMax) {
    alarmaTemp = false; registrarEvento("temp_max", false, temperatura, umbralTempMax);
  }
  if (alarmaHum && hayHum && humedad > umbralHumMin) {
    alarmaHum = false; registrarEvento("humedad_min", false, humedad, umbralHumMin);
  }
  if (alarmaLuz && hayLuz && luzPct > umbralLuzMin) {
    alarmaLuz = false; registrarEvento("luz_min", false, luzPct, umbralLuzMin);
  }
  evaluarAlarmas();

  responderUmbrales(200, true);
}

// ============================================================
// RETO 1: GET /api/eventos  (del mas antiguo al mas reciente)
// ============================================================
void handleGetEventos() {
  Serial.println("GET /api/eventos");
  JsonDocument doc;
  doc["dispositivo"]   = NOMBRE_NODO;
  doc["total"]         = eventosTotal;
  doc["total_historico"] = eventosNumero;
  agregarEstadoAlarma(doc);
  JsonArray arr = doc["eventos"].to<JsonArray>();
  unsigned long primerId = eventosNumero - eventosTotal + 1;
  for (int i = 0; i < eventosTotal; i++) {
    const Evento& ev = eventos[(eventosInicio + i) % MAX_EVENTOS];
    JsonObject o = arr.add<JsonObject>();
    o["id"]       = primerId + i;
    o["umbral"]   = ev.umbral;
    o["tipo"]     = ev.activada ? "activada" : "normalizada";
    o["valor"]    = ev.valor;
    o["limite"]   = ev.limite;
    o["uptime_s"] = ev.seg;
  }
  enviarJSON(200, doc);
}

void handleDeleteEventos() {
  Serial.println("DELETE /api/eventos");
  eventosInicio = 0;
  eventosTotal  = 0;
  JsonDocument doc;
  doc["eventos_borrados"] = true;
  enviarJSON(200, doc);
}

void handleNoEncontrada() {
  JsonDocument doc;
  doc["error"] = "ruta no encontrada";
  doc["ruta"]  = server.uri();
  enviarJSON(404, doc);
}

// ============================================================
// setup()
// ============================================================
void setup() {
  Serial.begin(115200);
#if ARDUINO_USB_CDC_ON_BOOT
  // En el C3 con "USB CDC On Boot", si nadie lee el puerto USB
  // (Monitor Serie cerrado) cada Serial.print se queda esperando
  // y la API tarda 2-4 s en responder. Con 0 ya no espera.
  Serial.setTxTimeoutMs(0);
#endif
  pinMode(PIN_LED, OUTPUT);
#if LDR_DIGITAL
  pinMode(PIN_LDR, INPUT);   // el modulo ya trae su resistencia pull-up
#endif
  digitalWrite(PIN_LED, LOW);
  pinMode(PIN_ALARMA, OUTPUT);
  digitalWrite(PIN_ALARMA, ALARMA_OFF);  // la alarma arranca apagada
  dht.begin();

  // 1) Los umbrales se leen de NVS ANTES de todo: esta es la
  //    evidencia de que sobreviven al reinicio.
  cargarUmbrales();
  imprimirUmbrales("cargados de NVS al arrancar");

  WiFi.begin(ssid, password);
  // Algunas placas ESP32-C3 "SuperMini" tienen la antena mal
  // adaptada y no conectan a potencia maxima. Si se queda en
  // "Conectando a Wi-Fi....", descomenta esta linea:
  // WiFi.setTxPower(WIFI_POWER_8_5dBm);
  Serial.print("Conectando a Wi-Fi");
  while (WiFi.status() != WL_CONNECTED) {
    delay(500); Serial.print(".");
  }
  Serial.println("\nConectado a la red");
  Serial.print("Tu API vive en: http://");
  Serial.println(WiFi.localIP());

  // mDNS: la placa tambien responde a http://<NOMBRE_NODO>.local,
  // un nombre que NO cambia aunque el router le de otra IP.
  if (MDNS.begin(NOMBRE_NODO)) {
    MDNS.addService("http", "tcp", 80);
    Serial.printf("Tambien en:      http://%s.local\n", NOMBRE_NODO);
  }

  // GET /api queda abierto: solo dice que la API existe.
  // Todo lo demas pasa por proteger() -> 401 sin token valido.
  server.on("/api", HTTP_GET, handleIndice);
  server.on("/api/estado", HTTP_GET, proteger(handleEstado));
  server.on("/api/sensores", HTTP_GET, proteger(handleSensores));
  server.on("/api/sensores/temperatura", HTTP_GET, proteger(handleTemperatura));
  server.on("/api/historial", HTTP_GET, proteger(handleHistorial));
  server.on("/api/led", HTTP_POST, proteger(handleLed));
  // --- Reto 1 ---
  server.on("/api/umbrales", HTTP_GET,  proteger(handleGetUmbrales));
  server.on("/api/umbrales", HTTP_POST, proteger(handlePostUmbrales));
  server.on("/api/eventos",  HTTP_GET,  proteger(handleGetEventos));
  server.on("/api/eventos",  HTTP_DELETE, proteger(handleDeleteEventos));
  server.onNotFound(handleNoEncontrada);

  // WebServer descarta los encabezados que no se le piden:
  // sin esta linea, hasHeader("X-API-Key") siempre seria false.
  const char* encabezados[] = { "X-API-Key" };
  server.collectHeaders(encabezados, 1);

  server.begin();
  Serial.println("Servidor HTTP iniciado (puerto 80) en " PLACA);
}

// ============================================================
// loop(): sin delay(). Tres trabajos:
//  1. Atender peticiones HTTP.
//  2. Cada 2 s: leer sensores y VIGILAR umbrales (el DHT11/22 no
//     admite lecturas mas rapidas que cada 2 s).
//  3. Cada 10 s: guardar lectura en el historial.
// ============================================================
unsigned long ultimaVigilancia = 0;
unsigned long ultimoHistorial  = 0;

void loop() {
  server.handleClient();

  if (millis() - ultimaVigilancia >= 2000) {
    ultimaVigilancia = millis();
    if (leerSensores()) {
      evaluarAlarmas();
    } else {
      Serial.println("[DHT] lectura fallida, se conserva la anterior");
    }
  }

  if (millis() - ultimoHistorial >= 10000) {
    ultimoHistorial = millis();
    if (hayLectura) {
      if (histTotal < 10) histTotal++;
      for (int i = 0; i < 9; i++) historial[i] = historial[i + 1];
      historial[9] = { temperatura, humedad, luzPct, millis() / 1000 };
    }
  }
}
