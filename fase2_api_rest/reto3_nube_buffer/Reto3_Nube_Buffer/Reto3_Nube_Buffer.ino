// ============================================================
// RETO 3 - Telemetria a ThingSpeak con bufer offline
//          (store-and-forward)  (API REST en ESP32 - Tema 4.3)
//
// Cada 30 s la ESP32 toma una lectura, le asigna un ID unico
// (contador guardado en NVS) y su hora real (NTP), y la mete
// en un BUFER CIRCULAR de 60 lecturas (30 min sin red).
// Cuando hay Wi-Fi y la nube responde, el bufer se vacia en
// orden con el "bulk update" de ThingSpeak: cada lectura viaja
// con su created_at original, asi el hueco se llena en su lugar
// de la grafica. Una lectura solo sale del bufer cuando
// ThingSpeak confirma que la recibio.
//
// Sin duplicados: antes de cada envio se pregunta a ThingSpeak
// el ultimo ID que guardo (field4) y se descartan del bufer las
// lecturas con ID <= ese valor. Si un envio llego a la nube
// pero la respuesta se perdio, no se vuelve a mandar.
//
//   GET /api/nube  -> estado: Wi-Fi, hora, pendientes, enviadas
//
// ---- Lo que viene del Reto 2 ----
// RETO 2 - Nodo de la red de 3 mesas, protegido con token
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
#include <HTTPClient.h>    // Reto 3: peticiones a la nube
#include <WiFiClientSecure.h>
#include <time.h>          // Reto 3: hora real por NTP

// --- Credenciales y nombre del nodo --------------------------
const char* ssid        = "TU_SSID_WIFI";
const char* password    = "TU_PASSWORD_WIFI";
const char* NOMBRE_NODO = "esp32-mesa-03";

// --- Token de la API (Reto 2) --------------------------------
// Cambialo por una clave tuya. El cliente debe mandarla en el
// encabezado X-API-Key de cada peticion.
const char* API_KEY = "iot-mesa03-2026";

// --- ThingSpeak (Reto 3) -------------------------------------
// Crea un canal con 4 campos:
//   Field 1 = Temperatura, Field 2 = Humedad, Field 3 = Luz,
//   Field 4 = ID lectura
// y copia aqui los datos de la pestana "API Keys" del canal.
const char* NUBE_URL = "https://api.thingspeak.com";
const unsigned long TS_CHANNEL_ID = 0;              // <-- Channel ID
const char* TS_WRITE_KEY = "TU_WRITE_API_KEY";      // <-- Write API Key
const char* TS_READ_KEY  = "TU_READ_API_KEY";       // <-- Read API Key
const unsigned long INTERVALO_NUBE_MS = 30000;      // una lectura cada 30 s

// --- Pines para ESP32-C3 -------------------------------------
// El C3 solo tiene GPIO 0..21 (no existen 15 ni 34 de la ESP32
// clasica). Se evitan los pines de arranque 2, 8 y 9, y los
// 12..17 de la memoria flash. El LDR va en GPIO 3 porque es
// ADC1: el ADC2 (GPIO 5) no es confiable con el Wi-Fi activo.
#define PIN_DHT    4      // Datos del DHT11
#define PIN_LDR    3      // DO del modulo LDR (o AO / divisor)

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
#define TIPO_DHT   DHT11  // Cambia a DHT22 si usas ese sensor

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
unsigned long msUltimaLectura = 0;  // millis() de la ultima lectura valida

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
  float t = dht.readTemperature();
  float h = dht.readHumidity();
  if (isnan(t) || isnan(h)) return false;
  temperatura = t;
  humedad = h;
#if LDR_DIGITAL
  // El comparador ya decide luz / oscuro segun el potenciometro.
  luzPct = (digitalRead(PIN_LDR) == LDR_DO_CON_LUZ) ? 100 : 0;
#else
  luzPct = map(analogRead(PIN_LDR), 0, 4095, 0, 100);
#endif
  hayLectura = true;
  msUltimaLectura = millis();   // Reto 3: para no subir datos viejos
  return true;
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
  if (!alarmaHum && humedad <= umbralHumMin) {
    alarmaHum = true;
    registrarEvento("humedad_min", true, humedad, umbralHumMin);
  } else if (alarmaHum && humedad >= umbralHumMin + HIST_HUM) {
    alarmaHum = false;
    registrarEvento("humedad_min", false, humedad, umbralHumMin);
  }

  // --- Luz minima ---
  if (!alarmaLuz && luzPct <= umbralLuzMin) {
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
  doc["humedad_pct"]   = humedad;
  doc["luz_pct"]       = luzPct;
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
  rutas.add("GET /api/nube");
  enviarJSON(200, doc);
}

void handleEstado() {
  JsonDocument doc;
  doc["dispositivo"] = NOMBRE_NODO;
  doc["ip"]          = WiFi.localIP().toString();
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
    o["humedad_pct"]   = historial[i].h;
    o["luz_pct"]       = historial[i].luz;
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
// RETO 3: telemetria con bufer offline (store-and-forward)
// ============================================================
struct Pendiente {
  uint32_t id;          // ID unico y creciente (contador en NVS)
  float t, h;
  int luz;
  time_t epoch;         // hora UTC de la lectura (0 si aun no habia hora)
  unsigned long ms;     // millis() de la lectura, para calcular la hora despues
};
#define BUFER_MAX 60    // 60 x 30 s = 30 minutos sin red
#define LOTE_MAX  30    // lecturas por envio
Pendiente bufer[BUFER_MAX];
int buferInicio = 0, buferTotal = 0;
uint32_t siguienteId = 1;
unsigned long enviadasTotal = 0, descartadasDup = 0, perdidasBufer = 0;
unsigned long ultimaTelemetria = 0, ultimoIntentoEnvio = 0, ultimoIntentoWiFi = 0;
unsigned long ultimoEnvioOk = 0;
bool huboEnvioOk = false, huboIntento = false, wifiAntes = false;
String ultimoErrorNube = "";

bool nubeConfigurada() {
  return TS_CHANNEL_ID != 0 && strcmp(TS_WRITE_KEY, "TU_WRITE_API_KEY") != 0;
}
bool horaValida() { return time(nullptr) > 1700000000; }  // despues de nov-2023

time_t epochDe(const struct Pendiente& p) {
  if (p.epoch) return p.epoch;
  // Lectura tomada antes de tener hora: se calcula hacia atras
  return time(nullptr) - (time_t)((millis() - p.ms) / 1000);
}

String horaUTC(time_t e) {
  char s[24];
  struct tm t; gmtime_r(&e, &t);
  strftime(s, sizeof(s), "%Y-%m-%dT%H:%M:%SZ", &t);  // ISO 8601
  return String(s);
}

void guardarSiguienteId() {
  prefs.begin("nube", false);
  prefs.putUInt("sig_id", siguienteId);
  prefs.end();
}

// --- Copia del bufer en NVS ---------------------------------
// Mientras haya lecturas pendientes, el bufer tambien se guarda
// en NVS: si la placa se reinicia (o se desconecta) durante una
// caida de Wi-Fi, las lecturas se recuperan al arrancar.
// Cuando el bufer se vacia se guarda una sola vez (vacio), asi
// en operacion normal casi no se escribe la memoria flash.
Pendiente copiaNVS[BUFER_MAX];
bool buferEnNVS = false;

void guardarBufer() {
  for (int i = 0; i < buferTotal; i++) copiaNVS[i] = bufer[(buferInicio + i) % BUFER_MAX];
  prefs.begin("nube", false);
  prefs.putUInt("buf_n", buferTotal);
  if (buferTotal > 0) prefs.putBytes("buf", copiaNVS, sizeof(Pendiente) * buferTotal);
  prefs.end();
  buferEnNVS = buferTotal > 0;
}

void cargarBufer() {
  prefs.begin("nube", true);
  int n = prefs.getUInt("buf_n", 0);
  size_t leidos = n > 0 ? prefs.getBytes("buf", copiaNVS, sizeof(Pendiente) * min(n, BUFER_MAX)) : 0;
  prefs.end();
  if (n <= 0 || leidos != sizeof(Pendiente) * min(n, BUFER_MAX)) return;
  buferInicio = 0; buferTotal = 0;
  for (int i = 0; i < min(n, BUFER_MAX); i++) {
    if (copiaNVS[i].epoch == 0) continue;   // sin hora real: no se puede ubicar en la grafica
    bufer[buferTotal++] = copiaNVS[i];
  }
  buferEnNVS = buferTotal > 0;
  Serial.printf("[NUBE] recuperadas %d lecturas pendientes desde NVS (tras reinicio)\n", buferTotal);
}

void encolarLectura() {
  Pendiente p = { siguienteId++, temperatura, humedad, luzPct,
                  horaValida() ? time(nullptr) : 0, millis() };
  guardarSiguienteId();   // el ID nunca se repite, ni tras reiniciar
  if (buferTotal == BUFER_MAX) {     // lleno: se pierde la mas antigua
    buferInicio = (buferInicio + 1) % BUFER_MAX;
    buferTotal--;
    perdidasBufer++;
    Serial.println("[NUBE] bufer lleno: se descarta la lectura mas antigua");
  }
  bufer[(buferInicio + buferTotal) % BUFER_MAX] = p;
  buferTotal++;
  Serial.printf("[NUBE] lectura #%lu guardada en bufer (%d pendientes)%s  [IP %s]\n",
                (unsigned long)p.id, buferTotal,
                WiFi.status() == WL_CONNECTED ? "" : "  <- SIN WI-FI",
                WiFi.localIP().toString().c_str());
  // Sin red, o con lecturas atrasadas: la copia va tambien a NVS
  if (WiFi.status() != WL_CONNECTED || buferTotal > 1) guardarBufer();
}

// Una peticion HTTP(S). Devuelve el codigo (<=0 si fallo la red).
int peticion(const String& url, const String* cuerpo, String& respuesta) {
  WiFiClient plano;
  WiFiClientSecure seguro;
  HTTPClient http;
  bool ok;
  if (url.startsWith("https")) {
    seguro.setInsecure();   // laboratorio: no se valida el certificado
    ok = http.begin(seguro, url);
  } else {
    ok = http.begin(plano, url);
  }
  if (!ok) { respuesta = "URL invalida"; return -1; }
  http.setConnectTimeout(5000);
  http.setTimeout(5000);
  int codigo;
  if (cuerpo) {
    http.addHeader("Content-Type", "application/json");
    codigo = http.POST(*cuerpo);
  } else {
    codigo = http.GET();
  }
  respuesta = codigo > 0 ? http.getString() : HTTPClient::errorToString(codigo);
  http.end();
  return codigo;
}

// Ultimo ID que ThingSpeak tiene guardado en field4.
// Devuelve 0 si el canal esta vacio y -1 si no se pudo preguntar.
long ultimoIdEnNube() {
  String r;
  String url = String(NUBE_URL) + "/channels/" + TS_CHANNEL_ID +
               "/fields/4/last.txt?api_key=" + TS_READ_KEY;
  int c = peticion(url, nullptr, r);
  if (c != 200) { ultimoErrorNube = "leer ultimo ID: " + (c > 0 ? "HTTP " + String(c) : r); return -1; }
  r.trim();
  long v = r.toInt();
  return v > 0 ? v : 0;     // "-1" o vacio = canal sin datos
}

void intentarEnvio() {
  if (buferTotal == 0 || !nubeConfigurada()) return;
  if (WiFi.status() != WL_CONNECTED || !horaValida()) return;
  // ThingSpeak gratuito: maximo una escritura cada 15 s
  if (huboIntento && millis() - ultimoIntentoEnvio < 16000) return;
  ultimoIntentoEnvio = millis();
  huboIntento = true;

  // 1) Sin duplicados: quitar lo que la nube ya tiene
  long ultimo = ultimoIdEnNube();
  if (ultimo < 0) {
    Serial.printf("[NUBE] no responde (%s). %d lecturas siguen en el bufer\n",
                  ultimoErrorNube.c_str(), buferTotal);
    return;
  }
  while (buferTotal > 0 && (long)bufer[buferInicio].id <= ultimo) {
    Serial.printf("[NUBE] #%lu ya estaba en la nube: se descarta (sin duplicar)\n",
                  (unsigned long)bufer[buferInicio].id);
    buferInicio = (buferInicio + 1) % BUFER_MAX;
    buferTotal--;
    descartadasDup++;
  }
  if (buferTotal == 0) { if (buferEnNVS) guardarBufer(); return; }

  // 2) Lote en orden, cada lectura con su hora original
  int n = min(buferTotal, LOTE_MAX);
  JsonDocument doc;
  doc["write_api_key"] = TS_WRITE_KEY;
  JsonArray ups = doc["updates"].to<JsonArray>();
  for (int i = 0; i < n; i++) {
    const Pendiente& p = bufer[(buferInicio + i) % BUFER_MAX];
    JsonObject u = ups.add<JsonObject>();
    u["created_at"] = horaUTC(epochDe(p));
    u["field1"] = p.t;
    u["field2"] = p.h;
    u["field3"] = p.luz;
    u["field4"] = p.id;
  }
  String cuerpo, r;
  serializeJson(doc, cuerpo);
  uint32_t desde = bufer[buferInicio].id;
  uint32_t hasta = bufer[(buferInicio + n - 1) % BUFER_MAX].id;
  int c = peticion(String(NUBE_URL) + "/channels/" + TS_CHANNEL_ID + "/bulk_update.json", &cuerpo, r);

  // 3) Solo si la nube confirma, salen del bufer
  if (c == 200 || c == 202) {
    buferInicio = (buferInicio + n) % BUFER_MAX;
    buferTotal -= n;
    enviadasTotal += n;
    ultimoEnvioOk = millis();
    huboEnvioOk = true;
    ultimoErrorNube = "";
    Serial.printf("[NUBE] enviadas %d lecturas en orden (#%lu a #%lu). Quedan %d\n",
                  n, (unsigned long)desde, (unsigned long)hasta, buferTotal);
    if (buferEnNVS) guardarBufer();   // actualiza (o vacia) la copia en NVS
  } else {
    ultimoErrorNube = c > 0 ? "HTTP " + String(c) + " " + r : r;
    Serial.printf("[NUBE] fallo el envio (%s). %d lecturas siguen en el bufer\n",
                  ultimoErrorNube.c_str(), buferTotal);
    guardarBufer();
  }
}

// Reconexion Wi-Fi sin bloquear el loop
void vigilarWiFi() {
  bool ahora = WiFi.status() == WL_CONNECTED;
  if (ahora != wifiAntes) {
    wifiAntes = ahora;
    if (ahora) {
      Serial.printf("[WIFI] reconectado (%s). Se vaciara el bufer\n", WiFi.localIP().toString().c_str());
      huboIntento = false;   // intentar enviar ya
    } else {
      Serial.println("[WIFI] se perdio la conexion: las lecturas se guardan en el bufer");
    }
  }
  // La ESP32 ya reintenta sola (setAutoReconnect). Solo se fuerza
  // un reintento cada 60 s por si se quedo atorada; hacerlo mas
  // seguido llena el Monitor Serie de "sta is connecting".
  if (!ahora && millis() - ultimoIntentoWiFi >= 60000) {
    ultimoIntentoWiFi = millis();
    WiFi.reconnect();
  }
}

void handleNube() {
  JsonDocument doc;
  doc["dispositivo"]        = NOMBRE_NODO;
  doc["nube"]               = NUBE_URL;
  doc["configurada"]        = nubeConfigurada();
  doc["wifi"]               = WiFi.status() == WL_CONNECTED;
  doc["hora_sincronizada"]  = horaValida();
  if (horaValida()) doc["hora_utc"] = horaUTC(time(nullptr));
  doc["intervalo_s"]        = INTERVALO_NUBE_MS / 1000;
  doc["pendientes"]         = buferTotal;
  doc["capacidad_bufer"]    = BUFER_MAX;
  doc["siguiente_id"]       = siguienteId;
  doc["enviadas"]           = enviadasTotal;
  doc["descartadas_duplicadas"] = descartadasDup;
  doc["perdidas_bufer_lleno"]   = perdidasBufer;
  if (huboEnvioOk) doc["ultimo_envio_ok_hace_s"] = (millis() - ultimoEnvioOk) / 1000;
  doc["ultimo_error"]       = ultimoErrorNube;
  JsonArray ids = doc["ids_pendientes"].to<JsonArray>();
  for (int i = 0; i < buferTotal; i++) ids.add(bufer[(buferInicio + i) % BUFER_MAX].id);
  enviarJSON(200, doc);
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
  // Reto 3: no se espera para siempre. Si no hay red en 20 s,
  // la placa arranca igual y guarda las lecturas en el bufer.
  unsigned long t0 = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - t0 < 20000) {
    delay(500); Serial.print(".");
  }
  WiFi.setAutoReconnect(true);
  wifiAntes = WiFi.status() == WL_CONNECTED;
  Serial.println(wifiAntes ? "\nConectado a la red" : "\nSin Wi-Fi por ahora: se reintentara en el loop");

  // Reto 3: hora real (UTC) por NTP para el created_at de cada lectura
  configTime(0, 0, "pool.ntp.org", "time.google.com");
  prefs.begin("nube", true);
  siguienteId = prefs.getUInt("sig_id", 1);
  prefs.end();
  cargarBufer();   // lecturas que quedaron pendientes antes de reiniciar
  ultimoIntentoWiFi = millis();
  if (wifiAntes) {
    t0 = millis();
    while (!horaValida() && millis() - t0 < 10000) delay(200);
    Serial.println(horaValida() ? "[NTP] hora: " + horaUTC(time(nullptr)) : "[NTP] aun sin hora");
    if (nubeConfigurada()) {
      long ultimo = ultimoIdEnNube();     // por si se borro la NVS
      if (ultimo >= (long)siguienteId) siguienteId = ultimo + 1;
    }
  }
  Serial.printf("[NUBE] %s. Siguiente ID de lectura: %lu\n",
                nubeConfigurada() ? "ThingSpeak configurado" : "FALTA configurar TS_CHANNEL_ID y las API keys",
                (unsigned long)siguienteId);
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
  // --- Reto 3 ---
  server.on("/api/nube", HTTP_GET, proteger(handleNube));
  server.onNotFound(handleNoEncontrada);

  // WebServer descarta los encabezados que no se le piden:
  // sin esta linea, hasHeader("X-API-Key") siempre seria false.
  const char* encabezados[] = { "X-API-Key" };
  server.collectHeaders(encabezados, 1);

  server.begin();
  Serial.println("Servidor HTTP iniciado (puerto 80)");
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

  // --- Reto 3: Wi-Fi, una lectura cada 30 s y envio a la nube ---
  vigilarWiFi();
  if (millis() - ultimaTelemetria >= INTERVALO_NUBE_MS) {
    ultimaTelemetria = millis();
    // Solo se sube una lectura FRESCA (de los ultimos 10 s). Si el
    // DHT dejo de responder, no se repite el ultimo valor como nuevo.
    if (hayLectura && millis() - msUltimaLectura < 10000) {
      encolarLectura();     // se envia en cuanto pasen 16 s del envio anterior
    } else {
      Serial.println("[NUBE] sin lectura reciente del DHT: no se sube nada");
    }
  }
  intentarEnvio();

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
