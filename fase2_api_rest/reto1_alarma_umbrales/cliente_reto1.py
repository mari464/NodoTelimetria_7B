# cliente_reto1.py - Pruebas del Reto 1 (alarma con umbrales en NVS)
#
# Uso:
#   python cliente_reto1.py configurar   -> manda umbrales y los lee de vuelta
#   python cliente_reto1.py verificar    -> (tras reiniciar) muestra que siguen
#   python cliente_reto1.py monitor      -> lecturas + eventos cada 3 s (Ctrl+C)
#   python cliente_reto1.py errores      -> prueba los codigos 400
#
# La IP de la placa se pregunta UNA vez y se guarda en ip_placa.txt.
# Las siguientes veces se usa sola; si la placa ya no responde ahi
# (p. ej. el router le dio otra IP), se vuelve a preguntar.
# Para forzar otra IP:  python cliente_reto1.py monitor --ip 192.168.1.60
import argparse
import time
from pathlib import Path

import requests

ARCHIVO_IP = Path(__file__).with_name("ip_placa.txt")
BASE = ""  # se llena en obtener_base()


def normalizar(texto):
    """'192.168.1.50' -> 'http://192.168.1.50' (requests necesita el http://)."""
    t = texto.strip().rstrip("/")
    if t and not t.startswith(("http://", "https://")):
        t = "http://" + t
    return t


def responde(base):
    """True si en esa direccion hay una API de la practica."""
    try:
        return requests.get(base + "/api", timeout=3).status_code == 200
    except requests.RequestException:
        return False


def obtener_base(ip_argumento):
    guardada = ARCHIVO_IP.read_text(encoding="utf-8").strip() if ARCHIVO_IP.exists() else ""
    candidata = normalizar(ip_argumento or guardada)

    if candidata:
        print(f"Probando {candidata} ...")
        if responde(candidata):
            ARCHIVO_IP.write_text(candidata, encoding="utf-8")
            return candidata
        print(f"La placa no responde en {candidata}.")

    while True:
        texto = input("IP de la placa (la del Monitor Serie, ej. 192.168.1.50): ")
        base = normalizar(texto)
        if not base:
            continue
        print(f"Probando {base} ...")
        if responde(base):
            ARCHIVO_IP.write_text(base, encoding="utf-8")
            print(f"OK, guardada en {ARCHIVO_IP.name}")
            return base
        print("No responde. Revisa la IP y que la PC este en la misma red Wi-Fi. (Ctrl+C para salir)")

UMBRALES = {"temp_max": 19, "humedad_min": 40, "luz_min": 20}  # temp_max ~2 C arriba del ambiente


def mostrar(r):
    print(f"  -> {r.status_code}  {r.json()}")


def configurar():
    print("POST /api/umbrales", UMBRALES)
    mostrar(requests.post(BASE + "/api/umbrales", json=UMBRALES, timeout=5))
    print("GET /api/umbrales")
    mostrar(requests.get(BASE + "/api/umbrales", timeout=5))


def verificar():
    estado = requests.get(BASE + "/api/estado", timeout=5).json()
    print(f"uptime_s = {estado['uptime_s']}  (un valor bajo confirma el reinicio)")
    u = requests.get(BASE + "/api/umbrales", timeout=5).json()
    print("Umbrales leidos despues del reinicio:", u)
    ok = all(abs(u[k] - v) < 0.01 for k, v in UMBRALES.items())
    print("OK: los umbrales sobrevivieron al reinicio" if ok
          else "ATENCION: los umbrales no coinciden con los configurados")


def monitor():
    vistos = 0
    print("Calienta el DHT11 con la mano o una secadora... (Ctrl+C para salir)")
    while True:
        try:
            r = requests.get(BASE + "/api/sensores", timeout=5)
            if r.status_code == 200:
                d = r.json()
                a = d["alarma"]
                print(f"T={d['temperatura_c']:.1f}C  H={d['humedad_pct']:.1f}%  "
                      f"L={d['luz_pct']}%  ACTUADOR={'ON ' if a['actuador'] else 'off'}  "
                      f"[temp:{a['temp_max']} hum:{a['humedad_min']} luz:{a['luz_min']}]")
            else:
                print("sensores:", r.status_code, r.json())

            ev = requests.get(BASE + "/api/eventos", timeout=5).json()
            nuevos = ev["total_historico"] - vistos
            if nuevos > 0:
                for e in ev["eventos"][-nuevos:]:
                    print(f"   EVENTO #{e['id']}: {e['umbral']} {e['tipo']} "
                          f"valor={e['valor']} limite={e['limite']} uptime_s={e['uptime_s']}")
                vistos = ev["total_historico"]
        except requests.RequestException as exc:
            print("sin respuesta de la placa:", exc)
        time.sleep(3)


def errores():
    pruebas = [
        ("texto que no es JSON", dict(data="hola")),
        ("sin campos validos", dict(json={"otro": 1})),
        ("tipo incorrecto", dict(json={"temp_max": "treinta"})),
        ("fuera de rango", dict(json={"humedad_min": 150})),
    ]
    for nombre, kwargs in pruebas:
        print(f"POST /api/umbrales ({nombre})")
        mostrar(requests.post(BASE + "/api/umbrales", timeout=5, **kwargs))


if __name__ == "__main__":
    acciones = {"configurar": configurar, "verificar": verificar,
                "monitor": monitor, "errores": errores}
    p = argparse.ArgumentParser(description="Pruebas del Reto 1")
    p.add_argument("accion", nargs="?", default="configurar", choices=acciones)
    p.add_argument("--ip", help="IP o nombre de la placa (se guarda para la proxima vez)")
    args = p.parse_args()
    try:
        BASE = obtener_base(args.ip)
        print(f"Usando {BASE}\n")
        acciones[args.accion]()
    except KeyboardInterrupt:
        print("\nSalida.")
