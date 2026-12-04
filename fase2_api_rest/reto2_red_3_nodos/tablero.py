# tablero.py - Reto 2: tablero de 3 nodos ESP32 que aguanta un nodo caido
#
#   python tablero.py            -> abre el tablero (la 1a vez pregunta los nodos)
#   python tablero.py --config   -> vuelve a preguntar IPs y tokens
#
# Diseno:
#  - Un HILO por nodo. Cada hilo consulta GET /api/sensores de su nodo
#    con timeout de 3 s, en paralelo con los otros dos. Si un nodo no
#    responde, solo se atrasa SU hilo: los otros siguen leyendo.
#  - El hilo principal solo dibuja la tabla cada segundo; nunca hace red,
#    asi que el tablero no se congela ni se cierra.
#  - Un nodo caido se marca "SIN CONEXION", conserva su ultima lectura
#    marcada como desactualizada y se reincorpora solo cuando vuelve.
#  - Cada consulta (exitosa o fallida) se guarda en lecturas.csv.
import argparse
import csv
import json
import os
import threading
import time
from collections import deque
from datetime import datetime
from pathlib import Path

import requests

AQUI = Path(__file__).resolve().parent
ARCHIVO_CONFIG = AQUI / "nodos.json"
ARCHIVO_CSV = AQUI / "lecturas.csv"
TIMEOUT_S = 3        # lo que pide el reto
INTERVALO_S = 5      # cada cuanto se consulta cada nodo

# Colores ANSI (os.system("") los activa en la consola de Windows)
VERDE, ROJO, AMARILLO, GRIS, NEGRITA, FIN = "\033[92m", "\033[91m", "\033[93m", "\033[90m", "\033[1m", "\033[0m"


# ---------------------------------------------------------------------------
# Configuracion de los nodos (se pregunta una vez y se guarda en nodos.json)
# ---------------------------------------------------------------------------
def normalizar(host):
    h = host.strip().rstrip("/")
    if h and not h.startswith(("http://", "https://")):
        h = "http://" + h
    return h


def preguntar_config():
    print("Configuracion de los 3 nodos (Enter acepta el valor entre corchetes)\n")
    previa = json.loads(ARCHIVO_CONFIG.read_text(encoding="utf-8")) if ARCHIVO_CONFIG.exists() else []
    nodos, clave_anterior = [], ""
    for i in range(3):
        p = previa[i] if i < len(previa) else {}
        nombre_def = p.get("nombre", f"esp32-mesa-0{i + 1}")
        host_def = p.get("host", "")
        clave_def = p.get("api_key", clave_anterior)
        print(f"--- Nodo {i + 1} ---")
        nombre = input(f"  Nombre [{nombre_def}]: ").strip() or nombre_def
        host = ""
        while not host:
            host = normalizar(input(f"  IP de la placa [{host_def}]: ") or host_def)
        clave = input(f"  X-API-Key [{clave_def}]: ").strip() or clave_def
        clave_anterior = clave
        nodos.append({"nombre": nombre, "host": host, "api_key": clave})
    ARCHIVO_CONFIG.write_text(json.dumps(nodos, indent=2, ensure_ascii=False), encoding="utf-8")
    print(f"\nGuardado en {ARCHIVO_CONFIG.name}\n")
    return nodos


def cargar_config(rehacer):
    if rehacer or not ARCHIVO_CONFIG.exists():
        return preguntar_config()
    return json.loads(ARCHIVO_CONFIG.read_text(encoding="utf-8"))


# ---------------------------------------------------------------------------
# Estado compartido
# ---------------------------------------------------------------------------
class Nodo:
    def __init__(self, nombre, host, api_key):
        self.nombre = nombre
        self.host = normalizar(host)
        self.api_key = api_key
        self.lock = threading.Lock()
        self.estado = "esperando"   # en_linea | sin_conexion | token_invalido | sensor_falla | error
        self.detalle = ""
        self.ultima = None          # ultimo JSON valido de /api/sensores
        self.ultima_ok = None       # time.time() de esa lectura
        self.caido_desde = None


class Registro:
    """Eventos para mostrar en pantalla + archivo CSV, protegidos con lock."""

    COLUMNAS = ["fecha", "hora", "nodo", "host", "estado",
                "temperatura_c", "humedad_pct", "luz_pct", "alarma", "detalle"]

    def __init__(self):
        self.lock = threading.Lock()
        self.eventos = deque(maxlen=8)
        nuevo = not ARCHIVO_CSV.exists() or ARCHIVO_CSV.stat().st_size == 0
        self.f = open(ARCHIVO_CSV, "a", newline="", encoding="utf-8-sig")
        self.csv = csv.writer(self.f)
        if nuevo:
            self.csv.writerow(self.COLUMNAS)
        self.filas = 0

    def evento(self, texto, color=""):
        with self.lock:
            self.eventos.append(f"{datetime.now():%H:%M:%S}  {color}{texto}{FIN}")

    def guardar(self, nodo, estado, datos, detalle):
        ahora = datetime.now()
        d = datos or {}
        alarma = d.get("alarma", {}).get("actuador") if isinstance(d.get("alarma"), dict) else ""
        fila = [ahora.strftime("%Y-%m-%d"), ahora.strftime("%H:%M:%S"), nodo.nombre, nodo.host, estado,
                d.get("temperatura_c", ""), d.get("humedad_pct", ""), d.get("luz_pct", ""), alarma, detalle]
        with self.lock:
            self.csv.writerow(fila)
            self.f.flush()
            self.filas += 1

    def cerrar(self):
        with self.lock:
            self.f.close()


# ---------------------------------------------------------------------------
# Hilo de cada nodo
# ---------------------------------------------------------------------------
def vigilar(nodo, reg, alto):
    sesion = requests.Session()
    sesion.headers["X-API-Key"] = nodo.api_key
    while not alto.is_set():
        inicio = time.time()
        datos, detalle = None, ""
        try:
            r = sesion.get(nodo.host + "/api/sensores", timeout=TIMEOUT_S)
            if r.status_code == 200:
                datos, nuevo = r.json(), "en_linea"
            elif r.status_code == 401:
                nuevo, detalle = "token_invalido", "401: " + r.json().get("error", "")
            elif r.status_code == 503:
                nuevo, detalle = "sensor_falla", "503: sensor no disponible"
            else:
                nuevo, detalle = "error", f"HTTP {r.status_code}"
        except requests.Timeout:
            nuevo, detalle = "sin_conexion", f"timeout de {TIMEOUT_S} s"
        except requests.ConnectionError:
            nuevo, detalle = "sin_conexion", "no se pudo conectar"
        except ValueError:
            nuevo, detalle = "error", "la respuesta no es JSON"

        with nodo.lock:
            antes = nodo.estado
            nodo.estado, nodo.detalle = nuevo, detalle
            if datos is not None:
                nodo.ultima, nodo.ultima_ok = datos, time.time()
            if nuevo == "en_linea":
                fuera = time.time() - nodo.caido_desde if nodo.caido_desde else None
                nodo.caido_desde = None
            elif nodo.caido_desde is None:
                nodo.caido_desde = time.time()

        if antes != nuevo:
            if nuevo == "en_linea" and antes != "esperando":
                extra = f" (estuvo fuera {fuera:.0f} s)" if fuera else ""
                reg.evento(f"{nodo.nombre} REINCORPORADO{extra}", VERDE)
            elif nuevo == "en_linea":
                reg.evento(f"{nodo.nombre} en linea", VERDE)
            elif nuevo == "sin_conexion":
                reg.evento(f"{nodo.nombre} SIN CONEXION ({detalle})", ROJO)
            else:
                reg.evento(f"{nodo.nombre} {nuevo.upper()} ({detalle})", AMARILLO)

        reg.guardar(nodo, nuevo, datos, detalle)
        alto.wait(max(0.0, INTERVALO_S - (time.time() - inicio)))


# ---------------------------------------------------------------------------
# Pantalla
# ---------------------------------------------------------------------------
def celda(texto, ancho, color=""):
    t = str(texto)[:ancho - 1].ljust(ancho)  # siempre deja un espacio entre columnas
    return f"{color}{t}{FIN}" if color else t


def dibujar(nodos, reg):
    lineas = [f"{NEGRITA}TABLERO RETO 2 - {len(nodos)} nodos{FIN}   {datetime.now():%Y-%m-%d %H:%M:%S}   "
              f"{GRIS}(consulta cada {INTERVALO_S} s, timeout {TIMEOUT_S} s){FIN}", ""]
    cab = (celda("NODO", 16) + celda("ESTADO", 16) + celda("TEMP", 9) + celda("HUM", 9) +
           celda("LUZ", 7) + celda("ALARMA", 8) + "DATO")
    lineas += [NEGRITA + cab + FIN, "-" * 82]
    ahora = time.time()
    for n in nodos:
        with n.lock:
            estado, detalle, d, t_ok = n.estado, n.detalle, n.ultima, n.ultima_ok
        color_estado = {"en_linea": VERDE, "sin_conexion": ROJO, "esperando": GRIS}.get(estado, AMARILLO)
        etiqueta = {"en_linea": "EN LINEA", "sin_conexion": "SIN CONEXION", "token_invalido": "TOKEN INVALIDO",
                    "sensor_falla": "SENSOR FALLA", "esperando": "esperando...", "error": "ERROR"}[estado]
        nombre = (d or {}).get("dispositivo", n.nombre)
        if d:
            vieja = estado != "en_linea"
            color_dato = AMARILLO if vieja else ""
            alarma = d.get("alarma", {}).get("actuador") if isinstance(d.get("alarma"), dict) else None
            edad = f"hace {ahora - t_ok:.0f} s" + (" DESACTUALIZADA" if vieja else "")
            # Un nodo sin DHT o sin LDR manda null: se muestra "-"
            temp = d.get("temperatura_c")
            hum = d.get("humedad_pct")
            luz = d.get("luz_pct")
            interna = "*" if d.get("temp_fuente") == "interna del chip" else ""
            fila = (celda(nombre, 16) + celda(etiqueta, 16, color_estado) +
                    celda(f"{temp:.1f} C{interna}" if temp is not None else "-", 9, color_dato) +
                    celda(f"{hum:.1f} %" if hum is not None else "-", 9, color_dato) +
                    celda(f"{luz} %" if luz is not None else "-", 7, color_dato) +
                    celda("ON" if alarma else "off", 8, ROJO if alarma else color_dato) +
                    (AMARILLO + edad + FIN if vieja else GRIS + edad + FIN))
        else:
            fila = (celda(nombre, 16) + celda(etiqueta, 16, color_estado) +
                    celda("-", 9) + celda("-", 9) + celda("-", 7) + celda("-", 8) + GRIS + "sin datos aun" + FIN)
        lineas.append(fila)
        if detalle:
            lineas.append(GRIS + "   " + n.host + "  ->  " + detalle + FIN)
    with reg.lock:
        eventos, filas = list(reg.eventos), reg.filas
    lineas += ["", NEGRITA + "Eventos" + FIN] + (eventos or [GRIS + "(ninguno)" + FIN])
    lineas += ["", GRIS + "* = temperatura interna del chip (nodo sin DHT).  - = sensor no conectado" + FIN]
    lineas += [GRIS + f"CSV: {ARCHIVO_CSV.name} ({filas} filas en esta sesion)   Ctrl+C para salir" + FIN]
    print("\033[H\033[J" + "\n".join(lineas), flush=True)


def main():
    ap = argparse.ArgumentParser(description="Tablero del Reto 2")
    ap.add_argument("--config", action="store_true", help="volver a preguntar IPs y tokens de los nodos")
    args = ap.parse_args()

    os.system("")  # activa los colores ANSI en la consola de Windows
    nodos = [Nodo(c["nombre"], c["host"], c["api_key"]) for c in cargar_config(args.config)]
    reg = Registro()
    alto = threading.Event()
    hilos = [threading.Thread(target=vigilar, args=(n, reg, alto), daemon=True, name=n.nombre) for n in nodos]
    for h in hilos:
        h.start()
    try:
        while True:
            dibujar(nodos, reg)
            time.sleep(1)
    except KeyboardInterrupt:
        pass
    finally:
        alto.set()
        for h in hilos:
            h.join(timeout=TIMEOUT_S + 1)
        reg.cerrar()
        print(f"\nTablero cerrado. Lecturas guardadas en {ARCHIVO_CSV}")


if __name__ == "__main__":
    main()
