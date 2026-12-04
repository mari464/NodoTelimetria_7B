// ============================================================================
//  Práctica de Laboratorio: ESP32 a AWS IoT Core con MQTT sobre mTLS
//  Asignatura: Internet de las Cosas (ITIC - ITSOEH)
//  Elaborado por: Prof. Saúl Isaí Soto Ortiz
// ----------------------------------------------------------------------------
//  Qué hace este programa:
//    1. Conecta la ESP32 al Wi-Fi.
//    2. Sincroniza el reloj por NTP (sin hora correcta NO hay TLS posible).
//    3. Abre una conexión MQTT cifrada con autenticación mutua (mTLS)
//       contra AWS IoT Core, puerto 8883, usando certificados X.509.
//    4. Publica telemetría en JSON cada 10 segundos en el topic:
//         esp32/<NOMBRE_DEL_THING>/telemetria
//    5. Se suscribe al topic de comandos:
//         esp32/<NOMBRE_DEL_THING>/comandos
//       y enciende/apaga el LED integrado (GPIO 2) al recibir "ON" / "OFF".
//
//  Archivos compañeros (deben estar en la MISMA carpeta que este sketch):
//    credenciales.h  -> tu red Wi-Fi, el endpoint de AWS y el nombre del Thing
//    certificados.h  -> la CA raíz, el certificado del dispositivo y su clave
//
//  *** REGLA DE SEGURIDAD DEL LABORATORIO ***
//  La clave privada es la IDENTIDAD de tu dispositivo: quien la tenga puede
//  hacerse pasar por tu ESP32. NUNCA la subas a un repositorio público ni la
//  compartas por mensajería. Este repositorio solo trae PLANTILLAS vacías.
// ============================================================================

#include <WiFi.h>             // Conexión Wi-Fi de la ESP32
#include <WiFiClientSecure.h> // Cliente TCP con TLS (cifrado + certificados)
#include <PubSubClient.h>     // Cliente MQTT (instalar desde el Gestor de Librerías)
#include <time.h>             // Reloj del sistema y sincronización NTP
#include <DHT.h>              // Reto 1: DHT real (Adafruit DHT sensor library)
#include <ArduinoJson.h>      // Reto 3: leer y escribir el documento del Shadow

#include "credenciales.h"     // WIFI_SSID, WIFI_PASSWORD, AWS_ENDPOINT, THING_NAME
#include "certificados.h"     // AWS_CA_RAIZ, AWS_CERT_DISPOSITIVO, AWS_CLAVE_PRIVADA

// ---------------------------------------------------------------------------
//  Adaptación del equipo: ESP32-C3 SuperMini con el mismo cableado de las
//  fases 1 y 2 (LED en GPIO 6, DHT11 en GPIO 4).
//  USAR_DHT 0 = práctica base (sensor interno del chip)
//  USAR_DHT 1 = Reto 1: temperatura y humedad reales del DHT11
// ---------------------------------------------------------------------------
#define USAR_DHT 1
#define PIN_DHT  4
#define TIPO_DHT DHT11        // DHT22 si se usa ese sensor
DHT dht(PIN_DHT, TIPO_DHT);

// ---------------------------------------------------------------------------
//  Constantes del programa
// ---------------------------------------------------------------------------
const int  PIN_LED            = 6;     // LED externo del nodo (GPIO 6 en la ESP32-C3)
const int  PUERTO_MQTTS       = 8883;  // Puerto MQTT seguro de AWS IoT Core
const long GMT_DESPLAZAMIENTO = 0;     // TLS trabaja en UTC: desplazamiento 0
const int  PERIODO_TELEMETRIA = 10000; // Publicar cada 10 s
const int  ESPERA_RECONEXION  = 5000;  // Reintentar conexión cada 5 s

// Los topics se construyen con el nombre del Thing: cada equipo trabaja
// SOLO en su propio espacio de topics, y la política de AWS lo obliga.
char topicTelemetria[80];
char topicComandos[80];

// Reto 3: topics reservados del Device Shadow clásico del Thing.
//   .../shadow/get           -> pedir el documento al arrancar
//   .../shadow/get/accepted  <- respuesta con desired y reported
//   .../shadow/update        -> reportar el estado real del LED
//   .../shadow/update/delta  <- AWS avisa cuando desired != reported
char topicShadowGet[96];
char topicShadowGetAceptado[96];
char topicShadowGetRechazado[96];   // si el shadow aun no existe
char topicShadowUpdate[96];
char topicShadowDelta[96];

// Objetos de red: primero el canal seguro (TLS) y encima el cliente MQTT.
WiFiClientSecure canalSeguro;
PubSubClient     clienteMQTT(canalSeguro);

// Estado del programa
bool          ledEncendido   = false;
unsigned long contador       = 0;   // Número de mensajes publicados
unsigned long ultimoEnvio    = 0;   // millis() del último envío
unsigned long ultimoIntento  = 0;   // millis() del último intento de conexión

// ---------------------------------------------------------------------------
//  Sincronizar el reloj por NTP.
//  ¿Por qué es OBLIGATORIO? Los certificados X.509 tienen ventana de validez
//  (fecha de emisión y de caducidad). Si el reloj de la ESP32 marca 1970,
//  el certificado de AWS "todavía no es válido" y el handshake TLS muere.
//  Esta función SÍ reintenta (máx. 3 rondas), a diferencia de copiar y pegar
//  un "reintentando..." que en realidad no reintenta nada.
// ---------------------------------------------------------------------------
bool sincronizarHora() {
  for (int ronda = 1; ronda <= 3; ronda++) {
    // Offset 0 (UTC): la validación de certificados se hace contra la hora
    // universal; la zona horaria local solo afectaría cómo se IMPRIME la hora.
    configTime(GMT_DESPLAZAMIENTO, 0, "pool.ntp.org", "time.google.com");
    Serial.print("Sincronizando reloj por NTP (intento ");
    Serial.print(ronda);
    Serial.print(") ");

    // Esperar hasta que el reloj supere una fecha razonable (nov 2023).
    // Antes de sincronizar, time() devuelve segundos desde 1970: casi 0.
    time_t ahora = time(nullptr);
    int esperas = 0;
    while (ahora < 1700000000 && esperas < 20) {  // 20 x 500 ms = 10 s por ronda
      delay(500);
      Serial.print(".");
      ahora = time(nullptr);
      esperas++;
    }

    if (ahora >= 1700000000) {
      Serial.println("\nReloj sincronizado: ");
      Serial.println(ctime(&ahora));  // Muestra la fecha/hora resultante
      return true;
    }
    Serial.println("\nSin respuesta NTP en esta ronda.");
  }
  Serial.println("[ERROR] No se pudo sincronizar el reloj. Sin hora no hay TLS:");
  Serial.println("        revisa que la red tenga salida a Internet (puerto UDP 123).");
  return false;
}

// ---------------------------------------------------------------------------
//  Callback de comandos: se ejecuta SOLO cuando llega un mensaje al topic
//  de comandos. El payload llega como arreglo de bytes SIN fin de cadena,
//  por eso se copia byte a byte y se agrega '\0' al final.
// ---------------------------------------------------------------------------
// ---------------------------------------------------------------------------
//  Reto 3: Device Shadow
// ---------------------------------------------------------------------------
void aplicarLed(bool encender, const char* origen) {
  ledEncendido = encender;
  digitalWrite(PIN_LED, encender ? HIGH : LOW);
  Serial.printf("-> LED %s (por %s)\n", encender ? "ENCENDIDO" : "APAGADO", origen);
}

// Reporta el estado REAL del LED. Si el cambio vino de un comando ON/OFF,
// tambien actualiza "desired" para que el shadow no lo regrese al valor viejo.
void reportarShadow(bool tambienDesired) {
  char doc[128];
  if (tambienDesired) {
    snprintf(doc, sizeof(doc), "{\"state\":{\"desired\":{\"led\":%s},\"reported\":{\"led\":%s}}}",
             ledEncendido ? "true" : "false", ledEncendido ? "true" : "false");
  } else {
    snprintf(doc, sizeof(doc), "{\"state\":{\"reported\":{\"led\":%s}}}", ledEncendido ? "true" : "false");
  }
  bool ok = clienteMQTT.publish(topicShadowUpdate, doc);
  Serial.printf("[SHADOW] %s %s\n", ok ? "reportado:" : "NO se pudo reportar:", doc);
}

// Mensajes que llegan del shadow: el documento completo al arrancar (get)
// o solo la diferencia cuando alguien cambia "desired" (delta).
void alRecibirShadow(const char* topic, byte* payload, unsigned int longitud) {
  // La primera vez el shadow no existe: AWS responde en get/rejected (404).
  // Se crea reportando el estado actual del LED.
  if (strcmp(topic, topicShadowGetRechazado) == 0) {
    Serial.println("[SHADOW] aun no existe en la nube: se crea con el estado actual");
    reportarShadow(true);
    return;
  }
  JsonDocument doc;
  if (deserializeJson(doc, payload, longitud)) {
    Serial.println("[SHADOW] JSON invalido, se ignora");
    return;
  }
  JsonVariant led;
  if (strcmp(topic, topicShadowGetAceptado) == 0) {
    led = doc["state"]["desired"]["led"];          // documento completo
    Serial.println("[SHADOW] documento recibido al conectar");
  } else {
    led = doc["state"]["led"];                     // delta: solo lo que cambio
    Serial.println("[SHADOW] delta recibido: desired cambio en la nube");
  }
  if (led.is<bool>()) {
    aplicarLed(led.as<bool>(), "Device Shadow (desired)");
  } else {
    Serial.println("[SHADOW] sin 'desired.led': se conserva el estado actual");
  }
  reportarShadow(false);
}

void alRecibirComando(char* topic, byte* payload, unsigned int longitud) {
  // Diagnóstico: registrar TODO mensaje que llega (topic + contenido)
  Serial.printf("[MQTT] llegó a %s (%u B): %.*s\n", topic, longitud, (int)min(longitud, 160u), (const char*)payload);
  // Reto 3: los topics $aws/.../shadow/... se atienden aparte
  if (strncmp(topic, "$aws/things/", 12) == 0) {
    alRecibirShadow(topic, payload, longitud);
    return;
  }
  char mensaje[32];
  unsigned int n = min(longitud, (unsigned int)(sizeof(mensaje) - 1));
  for (unsigned int i = 0; i < n; i++) mensaje[i] = (char)payload[i];
  mensaje[n] = '\0';

  Serial.print("Comando recibido en ");
  Serial.print(topic);
  Serial.print(": \"");
  Serial.print(mensaje);
  Serial.println("\"");

  if (strcmp(mensaje, "ON") == 0) {
    aplicarLed(true, "comando");
    reportarShadow(true);     // Reto 3: el shadow recuerda el ultimo estado pedido
  } else if (strcmp(mensaje, "OFF") == 0) {
    aplicarLed(false, "comando");
    reportarShadow(true);
  } else {
    Serial.println("-> Comando no reconocido (se esperaba ON u OFF). Se ignora.");
  }
}

// ---------------------------------------------------------------------------
//  Intentar la conexión MQTT sobre mTLS (un intento; el loop decide cuándo
//  reintentar, para no bloquear el programa en un while infinito).
// ---------------------------------------------------------------------------
bool conectarAWS() {
  // Cargar las tres piezas de la identidad ANTES de conectar:
  canalSeguro.setCACert(AWS_CA_RAIZ);               // ¿En quién confío? (Amazon)
  canalSeguro.setCertificate(AWS_CERT_DISPOSITIVO); // ¿Quién soy? (mi certificado)
  canalSeguro.setPrivateKey(AWS_CLAVE_PRIVADA);     // Lo pruebo con mi clave

  clienteMQTT.setServer(AWS_ENDPOINT, PUERTO_MQTTS);
  clienteMQTT.setBufferSize(1024);  // 256 B no alcanzan; el documento del shadow (con metadata) tampoco cabe en 512
  clienteMQTT.setKeepAlive(60);     // Latido cada 60 s para que AWS no cierre la sesión
  clienteMQTT.setCallback(alRecibirComando);

  Serial.print("Conectando a AWS IoT Core como \"");
  Serial.print(THING_NAME);
  Serial.print("\" ... ");

  // El Client ID ES el nombre del Thing: la política de mínimos privilegios
  // de esta práctica solo permite conectar con ese identificador.
  if (clienteMQTT.connect(THING_NAME)) {
    Serial.println("¡Conexión mTLS establecida!");
    clienteMQTT.subscribe(topicComandos);
    Serial.print("Suscrito a comandos en: ");
    Serial.println(topicComandos);
    // Reto 3: escuchar el shadow y pedir el estado deseado guardado en la nube
    clienteMQTT.subscribe(topicShadowDelta);
    clienteMQTT.subscribe(topicShadowGetAceptado);
    clienteMQTT.subscribe(topicShadowGetRechazado);
    clienteMQTT.publish(topicShadowGet, "");
    Serial.println("[SHADOW] pidiendo el estado deseado a la nube...");
    return true;
  }

  // Diagnóstico: código de estado de PubSubClient + detalle del error TLS.
  Serial.print("falló. rc=");
  Serial.print(clienteMQTT.state());
  char detalle[128];
  detalle[0] = '\0';
  canalSeguro.lastError(detalle, sizeof(detalle));   // core ESP32 3.x (antes: getLastSSLError)
  if (detalle[0] != '\0') {
    Serial.print(" | Error TLS: ");
    Serial.println(detalle);
  } else {
    Serial.println();
  }
  Serial.println("  Guía rápida: rc=-2 = no se abrió el canal seguro (certificados,");
  Serial.println("  hora o endpoint); rc=5 = AWS rechazó la identidad (política o");
  Serial.println("  certificado inactivo); rc=2 = Client ID no permitido por la política.");
  return false;
}

// ---------------------------------------------------------------------------
//  Publicar una lectura de telemetría en JSON.
//  Sin sensores externos: se usa el sensor INTERNO de temperatura del chip
//  (valor aproximado), la intensidad Wi-Fi (RSSI), la memoria libre y el
//  estado del LED. En el Reto 1 se sustituye por un DHT22 real.
// ---------------------------------------------------------------------------
void publicarTelemetria() {
  char payload[256];
#if USAR_DHT
  // Reto 1: SOLO cambia de dónde salen temperatura y humedad; el resto del
  // JSON y el topic son los mismos, así que la nube no nota la diferencia.
  float t = dht.readTemperature();
  float h = dht.readHumidity();
  if (isnan(t) || isnan(h)) {
    Serial.println("[DHT] lectura fallida: no se publica un dato inventado.");
    return;
  }
  snprintf(payload, sizeof(payload),
           "{\"dispositivo\":\"%s\",\"temperatura_c\":%.1f,\"humedad_pct\":%.1f,"
           "\"sensor\":\"DHT11\",\"rssi_dbm\":%d,\"heap_libre\":%u,\"led\":%s,\"contador\":%lu}",
           THING_NAME, t, h,
           WiFi.RSSI(),
           (unsigned int)ESP.getFreeHeap(),
           ledEncendido ? "true" : "false",
           (unsigned long)(contador + 1));
#else
  snprintf(payload, sizeof(payload),
           "{\"dispositivo\":\"%s\",\"temperatura_c\":%.1f,\"rssi_dbm\":%d,"
           "\"heap_libre\":%u,\"led\":%s,\"contador\":%lu}",
           THING_NAME,
           temperatureRead(),              // Sensor interno del ESP32 (°C aprox.)
           WiFi.RSSI(),                    // Intensidad de la señal Wi-Fi (dBm)
           (unsigned int)ESP.getFreeHeap(),// Memoria RAM libre (bytes)
           ledEncendido ? "true" : "false",
           (unsigned long)(contador + 1));
#endif

  if (clienteMQTT.publish(topicTelemetria, payload)) {
    contador++;
    Serial.print("Telemetría #");
    Serial.print(contador);
    Serial.print(" -> ");
    Serial.println(payload);
  } else {
    Serial.println("[ERROR] No se pudo publicar (¿payload mayor que el búfer de 512 B?).");
  }
}

// ---------------------------------------------------------------------------
//  setup(): se ejecuta una sola vez al encender o reiniciar la placa.
// ---------------------------------------------------------------------------
void setup() {
  Serial.setTxBufferSize(4096);   // búfer grande: no perder líneas en el arranque
  Serial.begin(115200);
#if ARDUINO_USB_CDC_ON_BOOT
  Serial.setTxTimeoutMs(0);   // ESP32-C3: no esperar si el Monitor Serie está cerrado
#endif
  pinMode(PIN_LED, OUTPUT);
  digitalWrite(PIN_LED, LOW);
#if USAR_DHT
  dht.begin();
#endif

  // Construir los topics propios a partir del nombre del Thing.
  snprintf(topicTelemetria, sizeof(topicTelemetria), "esp32/%s/telemetria", THING_NAME);
  snprintf(topicComandos,   sizeof(topicComandos),   "esp32/%s/comandos",   THING_NAME);
  snprintf(topicShadowGet,         sizeof(topicShadowGet),         "$aws/things/%s/shadow/get",          THING_NAME);
  snprintf(topicShadowGetAceptado, sizeof(topicShadowGetAceptado), "$aws/things/%s/shadow/get/accepted", THING_NAME);
  snprintf(topicShadowGetRechazado, sizeof(topicShadowGetRechazado), "$aws/things/%s/shadow/get/rejected", THING_NAME);
  snprintf(topicShadowUpdate,      sizeof(topicShadowUpdate),      "$aws/things/%s/shadow/update",       THING_NAME);
  snprintf(topicShadowDelta,       sizeof(topicShadowDelta),       "$aws/things/%s/shadow/update/delta", THING_NAME);

  // 1) Wi-Fi ------------------------------------------------------------
  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  Serial.print("Conectando al Wi-Fi");
  while (WiFi.status() != WL_CONNECTED) {
    delay(500);
    Serial.print(".");
  }
  Serial.print("\nWi-Fi conectado. IP local: ");
  Serial.println(WiFi.localIP());

  // 2) Reloj ------------------------------------------------------------
  sincronizarHora();   // Si falla, la conexión TLS fallará con rc=-2: ya sabes por qué.

  // 3) AWS --------------------------------------------------------------
  conectarAWS();
}

// ---------------------------------------------------------------------------
//  loop(): se repite para siempre. Nada de delays largos aquí dentro:
//  mientras loop() no corre, nadie atiende los mensajes que llegan.
// ---------------------------------------------------------------------------
void loop() {
  // Si el Wi-Fi se cayó, hay que recuperarlo antes que MQTT.
  if (WiFi.status() != WL_CONNECTED) {
    Serial.println("Wi-Fi perdido. Reconectando...");
    WiFi.reconnect();
    delay(1000);
    return;
  }

  // Reconexión NO bloqueante: un intento cada 5 s, sin congelar el programa.
  if (!clienteMQTT.connected()) {
    if (millis() - ultimoIntento >= ESPERA_RECONEXION) {
      ultimoIntento = millis();
      conectarAWS();
    }
    return;
  }

  clienteMQTT.loop();  // Atiende el latido (keep-alive) y los comandos entrantes

  // Telemetría periódica, temporizada con millis() (nunca con delay()).
  if (millis() - ultimoEnvio >= PERIODO_TELEMETRIA) {
    ultimoEnvio = millis();
    publicarTelemetria();
  }
}
