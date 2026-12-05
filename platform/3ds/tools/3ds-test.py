#!/usr/bin/env python3
"""
Boucle de test mkxp-z-3ds en une commande :

  1. télécharge le .3dsx du dernier build CI réussi (GitHub CLI `gh`) ;
  2. l'envoie à la 3DS et le lance (protocole 3dslink du Homebrew Launcher) ;
  3. reçoit le journal de l'appli en direct (stderr redirigé sur le réseau),
     l'affiche et l'enregistre dans logs/ ;
  4. avec --push-log, publie le journal sur la branche 3ds-logs du dépôt,
     pour que Claude puisse le lire directement.

Côté 3DS : ouvrir le Homebrew Launcher et appuyer sur Y (« netloader »).

Prérequis côté PC : Python 3.8+, GitHub CLI (`gh auth login` fait une fois).
Aucune autre dépendance (3dslink est réimplémenté ici).

Exemples :
  python 3ds-test.py                     # dernier build, 3DS trouvée automatiquement
  python 3ds-test.py --ip 192.168.1.42   # si la détection automatique échoue
  python 3ds-test.py --push-log          # + publication du journal pour Claude
  python 3ds-test.py --file mkxp-z-3ds.3dsx   # appli de test au lieu du jeu
"""

import argparse
import base64
import datetime
import json
import os
import pathlib
import shutil
import socket
import struct
import subprocess
import sys
import time
import zlib

REPO = "Tsaef/mkxp-z-3ds"
BRANCH = "3ds"
WORKFLOW = "3DS build"
LOG_BRANCH = "3ds-logs"
PORT = 17491  # port du netloader du Homebrew Launcher (et de link3dsConnectToHost)
CHUNK = 16 * 1024

HERE = pathlib.Path(__file__).resolve().parent


def gh(*args):
    if not shutil.which("gh"):
        sys.exit("GitHub CLI introuvable : installe-le (https://cli.github.com) puis `gh auth login`.")
    r = subprocess.run(["gh", *args], capture_output=True, text=True)
    if r.returncode != 0:
        sys.exit(f"gh {' '.join(args)} a échoué :\n{r.stderr.strip()}")
    return r.stdout


# --- 1. Dernier build CI -----------------------------------------------------

def download_latest(filename, run_id=None):
    if run_id is None:
        runs = json.loads(gh("run", "list", "-R", REPO, "-b", BRANCH, "-w", WORKFLOW,
                             "-s", "success", "-L", "1", "--json", "databaseId,headSha,displayTitle"))
        if not runs:
            sys.exit("Aucun build réussi trouvé sur la branche 3ds.")
        run = runs[0]
        run_id, sha, title = run["databaseId"], run["headSha"][:7], run["displayTitle"]
    else:
        run = json.loads(gh("run", "view", str(run_id), "-R", REPO, "--json", "headSha,displayTitle"))
        sha, title = run["headSha"][:7], run["displayTitle"]

    print(f"Build {sha} : {title}")
    dest = HERE / "artifacts" / sha
    found = list(dest.rglob(filename)) if dest.exists() else []
    if not found:
        dest.mkdir(parents=True, exist_ok=True)
        print("Téléchargement de l'artefact...")
        gh("run", "download", str(run_id), "-R", REPO, "-D", str(dest))
        found = list(dest.rglob(filename))
    if not found:
        sys.exit(f"{filename} absent de l'artefact du build {sha}.")
    return found[0], sha


# --- 2. Envoi 3dslink ---------------------------------------------------------

def find_3ds(timeout=6.0):
    """Diffusion UDP « 3dsboot » ; le Homebrew Launcher (Y) répond « boot3ds »."""
    rx = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    rx.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    rx.bind(("", PORT))
    rx.settimeout(0.15)
    tx = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    tx.setsockopt(socket.SOL_SOCKET, socket.SO_BROADCAST, 1)
    end = time.time() + timeout
    try:
        while time.time() < end:
            tx.sendto(b"3dsboot", ("255.255.255.255", PORT))
            try:
                data, addr = rx.recvfrom(256)
                if data.startswith(b"boot3ds"):
                    return addr[0]
            except socket.timeout:
                pass
    finally:
        rx.close()
        tx.close()
    return None


def recv_i32(sock):
    buf = b""
    while len(buf) < 4:
        part = sock.recv(4 - len(buf))
        if not part:
            raise ConnectionError("connexion fermée par la 3DS")
        buf += part
    return struct.unpack("<i", buf)[0]


def connect_3ds(ip, attempts=10):
    """Le Wi-Fi de la 3DS s'endort quand il est inactif : les premiers paquets se
    perdent le temps qu'il se réveille. On le réveille (UDP) et on réessaie."""
    waker = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    last = None
    try:
        for i in range(attempts):
            for _ in range(3):
                waker.sendto(b"3dsboot", (ip, PORT))
            try:
                return socket.create_connection((ip, PORT), timeout=3)
            except OSError as e:
                last = e
                print(f"  3DS pas encore prête ({i + 1}/{attempts})...")
                time.sleep(1)
    finally:
        waker.close()
    raise last


def send_3dsx(ip, path):
    data = path.read_bytes()
    name = path.name.encode()
    print(f"Envoi de {path.name} ({len(data) // 1024} Ko) à {ip}...")
    with connect_3ds(ip) as s:
        s.settimeout(60)
        s.sendall(struct.pack("<i", len(name)) + name + struct.pack("<i", len(data)))
        resp = recv_i32(s)
        if resp != 0:
            errors = {-1: "impossible de créer le fichier", -2: "plus de place sur la SD",
                      -3: "mémoire insuffisante"}
            sys.exit(f"Refusé par la 3DS : {errors.get(resp, resp)}")
        # Comme 3dslink : flux zlib découpé en blocs de 16 Ko au plus (taille du
        # tampon de réception du Homebrew Launcher), chacun précédé de sa taille.
        comp = zlib.compressobj()
        stream = b"".join([comp.compress(data), comp.flush()])
        for i in range(0, len(stream), CHUNK):
            block = stream[i:i + CHUNK]
            s.sendall(struct.pack("<i", len(block)) + block)
        recv_i32(s)
        # argv : argv[0] = chemin du .3dsx sur la SD (le HBL l'y enregistre)
        cmd = b"sdmc:/3ds/" + name + b"\0"
        s.sendall(struct.pack("<i", len(cmd)) + cmd)
    print("Lancé sur la 3DS.")


# --- 3. Réception du journal ---------------------------------------------------

def open_log_server():
    srv = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    srv.bind(("", PORT))
    srv.listen(1)
    return srv


def receive_log(srv, log_path, wait=60):
    print(f"En attente du journal (pare-feu : autoriser Python sur le port {PORT})...")
    srv.settimeout(wait)
    try:
        conn, addr = srv.accept()
    except socket.timeout:
        print("Aucune connexion de l'appli : build trop ancien ou plantage au démarrage ?")
        return False
    print(f"--- journal de {addr[0]} (Ctrl+C pour arrêter) ---")
    with conn, open(log_path, "wb") as f:
        conn.settimeout(None)
        try:
            while True:
                chunk = conn.recv(4096)
                if not chunk:
                    break
                f.write(chunk)
                f.flush()
                sys.stdout.write(chunk.decode("utf-8", "replace"))
                sys.stdout.flush()
        except KeyboardInterrupt:
            print("\n(arrêt demandé)")
    print(f"--- fin du journal, enregistré dans {log_path} ---")
    return True


# --- 4. Publication pour Claude ------------------------------------------------

def push_log(log_path):
    try:
        gh("api", f"repos/{REPO}/branches/{LOG_BRANCH}")
    except SystemExit:
        base = json.loads(gh("api", f"repos/{REPO}/git/ref/heads/{BRANCH}"))["object"]["sha"]
        gh("api", "-X", "POST", f"repos/{REPO}/git/refs",
           "-f", f"ref=refs/heads/{LOG_BRANCH}", "-f", f"sha={base}")
    content = base64.b64encode(log_path.read_bytes()).decode()
    gh("api", "-X", "PUT", f"repos/{REPO}/contents/logs/{log_path.name}",
       "-f", f"message=log {log_path.name}", "-f", f"content={content}", "-f", f"branch={LOG_BRANCH}")
    print(f"Journal publié sur la branche {LOG_BRANCH} : logs/{log_path.name}")


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--ip", help="IP de la 3DS (sinon détection automatique)")
    ap.add_argument("--file", default="mkxp-z-3ds-game.3dsx", help="fichier de l'artefact à lancer")
    ap.add_argument("--run", type=int, help="ID d'un run CI précis (défaut : le dernier réussi)")
    ap.add_argument("--local", help="envoyer ce .3dsx local au lieu de télécharger")
    ap.add_argument("--push-log", action="store_true", help="publier le journal sur la branche 3ds-logs")
    ap.add_argument("--wait", type=int, default=60, help="secondes d'attente de la connexion de l'appli")
    args = ap.parse_args()

    if args.local:
        path, sha = pathlib.Path(args.local), "local"
    else:
        path, sha = download_latest(args.file, args.run)

    ip = args.ip
    if not ip:
        print("Recherche de la 3DS (Homebrew Launcher ouvert, touche Y)...")
        ip = find_3ds()
        if not ip:
            sys.exit("3DS introuvable. Vérifie le netloader (Y) ou passe --ip.")

    srv = open_log_server()  # ouvert avant le lancement : l'appli se connecte au démarrage
    try:
        try:
            send_3dsx(ip, path)
        except OSError as e:
            sys.exit(f"Impossible de joindre la 3DS ({ip}) : {e.strerror or e}.\n"
                     "- Le netloader doit être actif à l'écran (Homebrew Launcher, touche Y).\n"
                     "- Sous WSL2, activer networkingMode=mirrored ou lancer le script avec le Python de Windows.")
        stamp = datetime.datetime.now().strftime("%Y%m%d-%H%M%S")
        log_dir = HERE / "logs"
        log_dir.mkdir(exist_ok=True)
        log_path = log_dir / f"{stamp}-{sha}.log"
        if receive_log(srv, log_path, args.wait) and args.push_log:
            push_log(log_path)
    finally:
        srv.close()


if __name__ == "__main__":
    main()
