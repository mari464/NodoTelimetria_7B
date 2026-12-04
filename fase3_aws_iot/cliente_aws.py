# ============================================================================
#  cliente_aws.py — Cliente MQTT de escritorio contra AWS IoT Core (mTLS)
#  Práctica de Laboratorio: ESP32 a AWS IoT Core con MQTT sobre mTLS
#  Internet de las Cosas (ITIC - ITSOEH) · Prof. Saúl Isaí Soto Ortiz
# ----------------------------------------------------------------------------
#  Hace lo mismo que la ESP32, pero desde la computadora, usando LOS MISMOS
#  tres archivos que descargaste de AWS (CA raíz, certificado y clave):
#    * Se suscribe a la telemetría de tu ESP32 y la muestra en pantalla.
#    * Te deja enviar los comandos ON / OFF al LED escribiéndolos en consola.
#
#  Requisitos:
#      pip install paho-mqtt
#
#  Uso (ajusta las rutas a donde guardaste tus archivos de AWS):
#      python cliente_aws.py
#
#  *** OJO, fenómeno importante de observar (va en las preguntas) ***
#  La política de la práctica solo permite conectar con Client ID igual al
#  nombre del Thing, así que este cliente usa el MISMO Client ID que la
#  ESP32. AWS IoT Core no admite dos sesiones con el mismo Client ID:
#  al conectar este script, la ESP32 se desconecta (y se reconectará sola
#  cuando cierres el script). No es un error: es el broker aplicando la
#  regla "un Client ID, una sesión". Para mirar telemetría SIN tumbar a la
#  ESP32 usa el MQTT Test Client de la consola de AWS (prueba P2).
# ============================================================================

import ssl
import time

import paho.mqtt.client as mqtt

# --- Configuración: edita estos cinco valores --------------------------------
ENDPOINT = "xxxxxxxxxxxxxx-ats.iot.us-east-2.amazonaws.com"  # Endpoint del equipo
THING_NAME = "ESP32_Mesa_03"          # Debe coincidir con credenciales.h

# Los tres archivos de AWS se leen de la carpeta del Escritorio donde se
# descargaron (fuera del repositorio, para que nunca se suban a GitHub).
from pathlib import Path
import sys
_CARPETA = Path.home() / "OneDrive" / "Desktop" / "AWS_certificados"
RUTA_CA = str(_CARPETA / "AmazonRootCA1.pem")                     # Autoridad raíz de Amazon
RUTA_CERT = str(next(_CARPETA.glob("*-certificate.pem.crt")))     # *-certificate.pem.crt
RUTA_CLAVE = str(next(_CARPETA.glob("*-private.pem.key")))        # *-private.pem.key (¡secreta!)

# Prueba P5: "python cliente_aws.py Invasor" conecta con otro Client ID
# para comprobar que la política lo rechaza.
CLIENT_ID = sys.argv[1] if len(sys.argv) > 1 else THING_NAME

TOPIC_TELEMETRIA = f"esp32/{THING_NAME}/telemetria"
TOPIC_COMANDOS = f"esp32/{THING_NAME}/comandos"


# --- Callbacks de paho-mqtt ---------------------------------------------------
def al_conectar(cliente, datos, flags, rc, propiedades=None):
    """Se ejecuta cuando el broker acepta (o rechaza) la conexión."""
    if rc == 0:
        print("Conectado a AWS IoT Core con mTLS.")
        print(f"Escuchando telemetría en: {TOPIC_TELEMETRIA}")
        print("Escribe ON u OFF para el LED, o 'salir' para terminar.\n")
        cliente.subscribe(TOPIC_TELEMETRIA)
    else:
        print(f"Conexión rechazada, rc={rc}. "
              "Revisa endpoint, certificados y que el certificado esté ACTIVO.")


def al_recibir(cliente, datos, mensaje):
    """Se ejecuta con cada mensaje que llega al topic de telemetría."""
    print(f"[Telemetría] {mensaje.payload.decode('utf-8')}")


def main():
    # client_id = nombre del Thing: la política no permite otro.
    # paho-mqtt 2.x exige indicar la versión de la API de callbacks.
    print(f"Conectando con Client ID: {CLIENT_ID}")
    cliente = mqtt.Client(mqtt.CallbackAPIVersion.VERSION2,
                          client_id=CLIENT_ID,
                          protocol=mqtt.MQTTv311)
    cliente.on_disconnect = lambda c, d, f, rc, p=None: print(f"[Desconectado por el broker] rc={rc}")
    cliente.on_connect = al_conectar
    cliente.on_message = al_recibir

    # El corazón de mTLS: TLS con certificado de cliente. La PC presenta
    # el mismo certificado X.509 que la ESP32 y valida al servidor con la CA.
    cliente.tls_set(ca_certs=RUTA_CA,
                    certfile=RUTA_CERT,
                    keyfile=RUTA_CLAVE,
                    tls_version=ssl.PROTOCOL_TLSv1_2)

    cliente.connect(ENDPOINT, port=8883, keepalive=60)
    cliente.loop_start()  # El cliente escucha en segundo plano

    try:
        while True:
            comando = input("> ").strip().upper()
            if comando == "SALIR":
                break
            if comando in ("ON", "OFF"):
                cliente.publish(TOPIC_COMANDOS, comando)
                print(f"Comando {comando} enviado a {TOPIC_COMANDOS}")
            elif comando == "INVADIR":
                # Prueba P5 (2a parte): publicar en el topic de OTRO equipo.
                # La política solo permite iot:Publish en esp32/<su Thing>/...,
                # así que AWS debe cortar la sesión en cuanto llegue este mensaje.
                ajeno = "esp32/ESP32_Mesa_01/telemetria"
                cliente.publish(ajeno, '{"intruso":true}')
                print(f"Intento de publicar en el topic AJENO: {ajeno}")
            elif comando:
                print("Comando no reconocido: escribe ON, OFF, INVADIR o salir.")
    except KeyboardInterrupt:
        pass
    finally:
        cliente.loop_stop()
        cliente.disconnect()
        print("Sesión cerrada. La ESP32 puede reconectarse ahora.")
        time.sleep(0.5)


if __name__ == "__main__":
    main()
