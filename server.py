#!/usr/bin/env python3
"""
Serveur web et API REST pour le systeme de presence RFID (Projet IoT - Groupe 18).
Utilise uniquement la bibliotheque standard Python 3 et une base SQLite locale.

Lancement :
    python server.py
Variables d'environnement optionnelles :
    ENSEIGNANT_PASS  (defaut : groupe18)
    DEVICE_KEY       (defaut : iot-groupe18)
    PORT             (defaut : 8080)
    DELAI_RETARD_SEC (defaut : 900)
"""

import csv
import hmac
import io
import json
import os
import re
import secrets
import sqlite3
import time
from contextlib import closing
from datetime import datetime
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from urllib.parse import urlparse

BASE_DIR = os.path.dirname(os.path.abspath(__file__))
DB_PATH = os.path.join(BASE_DIR, "projet_iot_bdd.db")

PASSWORD = os.environ.get("ENSEIGNANT_PASS") or "groupe18"
DEVICE_KEY = os.environ.get("DEVICE_KEY") or "iot-groupe18"
PORT = int(os.environ.get("PORT") or "8080")
DELAI_RETARD_SEC = int(os.environ.get("DELAI_RETARD_SEC") or "900")
SESSION_TTL = 3600

TOKENS = {}
LAST_DEVICE_EVENT = {"timestamp": 0.0, "uid": None, "status": None}

DEFAULT_STUDENTS = [
    ("A3F2C1B4", "G130002", "ELAGGUIDI", "Hafsa"),
    ("1B2C3D4E", "G130004", "DOUAGHRI", "Hiba"),
    ("DEADBEEF", "G130003", "JAABARI", "Rida"),
    ("CAFEBABE", "G130001", "CHIGUER", "Ayoub"),
]


def get_connection():
    conn = sqlite3.connect(DB_PATH, timeout=5)
    conn.row_factory = sqlite3.Row
    conn.execute("PRAGMA foreign_keys = ON")
    return conn


def init_db():
    """Cree les tables SQLite si necessaire et ajoute les etudiants de test si la base est vide."""
    with closing(get_connection()) as conn:
        conn.executescript(
            """
            CREATE TABLE IF NOT EXISTS etudiants (
                id INTEGER PRIMARY KEY AUTOINCREMENT,
                uid_rfid TEXT UNIQUE NOT NULL,
                cne TEXT UNIQUE NOT NULL,
                nom TEXT NOT NULL,
                prenom TEXT NOT NULL
            );

            CREATE TABLE IF NOT EXISTS seances (
                id INTEGER PRIMARY KEY AUTOINCREMENT,
                titre TEXT NOT NULL,
                date_seance DATE NOT NULL,
                heure_debut TIME NOT NULL,
                statut_seance TEXT DEFAULT 'EN_COURS'
            );

            CREATE TABLE IF NOT EXISTS emargements (
                id INTEGER PRIMARY KEY AUTOINCREMENT,
                etudiant_id INTEGER NOT NULL,
                seance_id INTEGER NOT NULL,
                heure_scan DATETIME,
                statut TEXT NOT NULL CHECK(statut IN ('A_L_HEURE', 'EN_RETARD', 'ABSENT')),
                duree_retard_sec INTEGER DEFAULT 0,
                justifie INTEGER NOT NULL DEFAULT 0,
                motif_justification TEXT DEFAULT '',
                FOREIGN KEY (etudiant_id) REFERENCES etudiants(id) ON DELETE CASCADE,
                FOREIGN KEY (seance_id) REFERENCES seances(id) ON DELETE CASCADE,
                UNIQUE(etudiant_id, seance_id)
            );

            CREATE TABLE IF NOT EXISTS logs_securite (
                id INTEGER PRIMARY KEY AUTOINCREMENT,
                uid_tente TEXT NOT NULL,
                type_alerte TEXT NOT NULL,
                date_heure DATETIME DEFAULT CURRENT_TIMESTAMP
            );
            """
        )
        cols = {
            row["name"]
            for row in conn.execute("PRAGMA table_info(emargements)").fetchall()
        }
        if "justifie" not in cols:
            conn.execute("ALTER TABLE emargements ADD COLUMN justifie INTEGER NOT NULL DEFAULT 0")
        if "motif_justification" not in cols:
            conn.execute("ALTER TABLE emargements ADD COLUMN motif_justification TEXT DEFAULT ''")
        count = conn.execute("SELECT COUNT(*) FROM etudiants").fetchone()[0]
        if count == 0:
            conn.executemany(
                "INSERT INTO etudiants (uid_rfid, cne, nom, prenom) VALUES (?, ?, ?, ?)",
                DEFAULT_STUDENTS,
            )
        conn.commit()


def query_all(sql, params=()):
    with closing(get_connection()) as conn:
        return [dict(row) for row in conn.execute(sql, params).fetchall()]


def close_open_sessions(conn):
    """Cloture les seances EN_COURS et marque les etudiants non pointes comme ABSENT."""
    open_rows = conn.execute(
        "SELECT id FROM seances WHERE statut_seance = 'EN_COURS'"
    ).fetchall()
    if not open_rows:
        return False

    for row in open_rows:
        seance_id = row["id"]
        conn.execute(
            """
            INSERT OR IGNORE INTO emargements (etudiant_id, seance_id, heure_scan, statut, duree_retard_sec)
            SELECT e.id, ?, NULL, 'ABSENT', 0
            FROM etudiants e
            WHERE NOT EXISTS (
                SELECT 1 FROM emargements m
                WHERE m.etudiant_id = e.id AND m.seance_id = ?
            )
            """,
            (seance_id, seance_id),
        )
        conn.execute(
            "UPDATE seances SET statut_seance = 'CLOTUREE' WHERE id = ?",
            (seance_id,),
        )
    return True


def start_session(titre):
    now = datetime.now()
    date_str = now.strftime("%Y-%m-%d")
    time_str = now.strftime("%H:%M:%S")
    with closing(get_connection()) as conn:
        close_open_sessions(conn)
        conn.execute(
            "INSERT INTO seances (titre, date_seance, heure_debut, statut_seance) VALUES (?, ?, ?, 'EN_COURS')",
            (titre, date_str, time_str),
        )
        conn.commit()
    return True, f"Seance '{titre}' demarree"


def close_session():
    with closing(get_connection()) as conn:
        closed = close_open_sessions(conn)
        conn.commit()
    if not closed:
        return False, "Aucune seance en cours"
    return True, "Seance cloturee"


def process_scan(uid):
    """Traite un passage de badge RFID et retourne (statut, nom_complet, message)."""
    now = datetime.now()
    now_str = now.strftime("%Y-%m-%d %H:%M:%S")

    with closing(get_connection()) as conn:
        seance = conn.execute(
            "SELECT * FROM seances WHERE statut_seance = 'EN_COURS' ORDER BY id DESC LIMIT 1"
        ).fetchone()

        if not seance:
            conn.execute(
                "INSERT INTO logs_securite (uid_tente, type_alerte, date_heure) VALUES (?, 'SEANCE_CLOTUREE', ?)",
                (uid, now_str),
            )
            conn.commit()
            return "SEANCE_CLOTUREE", "", "Aucune seance active"

        etudiant = conn.execute(
            "SELECT * FROM etudiants WHERE UPPER(uid_rfid) = ?",
            (uid,),
        ).fetchone()

        if not etudiant:
            conn.execute(
                "INSERT INTO logs_securite (uid_tente, type_alerte, date_heure) VALUES (?, 'TOKEN_INCONNU', ?)",
                (uid, now_str),
            )
            conn.commit()
            return "TOKEN_INCONNU", "", "Badge non enregistre"

        nom_complet = f"{etudiant['nom']} {etudiant['prenom']}"

        existing = conn.execute(
            "SELECT id FROM emargements WHERE etudiant_id = ? AND seance_id = ?",
            (etudiant["id"], seance["id"]),
        ).fetchone()

        if existing:
            conn.execute(
                "INSERT INTO logs_securite (uid_tente, type_alerte, date_heure) VALUES (?, 'DOUBLON', ?)",
                (uid, now_str),
            )
            conn.commit()
            return "DOUBLON", nom_complet, "Presence deja enregistree"

        debut_dt = datetime.strptime(
            f"{seance['date_seance']} {seance['heure_debut']}",
            "%Y-%m-%d %H:%M:%S",
        )
        elapsed_sec = max(0, int((now - debut_dt).total_seconds()))

        if elapsed_sec > DELAI_RETARD_SEC:
            statut = "EN_RETARD"
            retard_sec = elapsed_sec
            message = "Presence validee (en retard)"
        else:
            statut = "A_L_HEURE"
            retard_sec = 0
            message = "Presence validee (a l'heure)"

        conn.execute(
            """
            INSERT INTO emargements (etudiant_id, seance_id, heure_scan, statut, duree_retard_sec)
            VALUES (?, ?, ?, ?, ?)
            """,
            (etudiant["id"], seance["id"], now_str, statut, retard_sec),
        )
        conn.commit()
        return statut, nom_complet, message


def get_session_details(seance_id):
    seances = query_all("SELECT * FROM seances WHERE id = ?", (seance_id,))
    if not seances:
        return None
    seance = seances[0]
    en_cours = seance["statut_seance"] == "EN_COURS"
    liste = query_all(
        """
        SELECT e.id AS etudiant_id, e.cne, e.nom, e.prenom, e.uid_rfid,
               m.statut, m.heure_scan,
               COALESCE(m.duree_retard_sec, 0) AS retard_sec,
               COALESCE(m.justifie, 0) AS justifie,
               COALESCE(m.motif_justification, '') AS motif_justification
        FROM etudiants e
        LEFT JOIN emargements m
               ON m.etudiant_id = e.id AND m.seance_id = ?
        ORDER BY e.nom, e.prenom
        """,
        (seance_id,),
    )
    for row in liste:
        if row["statut"] is None:
            row["statut"] = "EN_ATTENTE" if en_cours else "ABSENT"
        elif row["statut"] == "ABSENT" and row["justifie"]:
            row["statut"] = "JUSTIFIE"
    return {"seance": seance, "liste": liste, "delai_retard_sec": DELAI_RETARD_SEC}


def get_global_stats():
    """Calcule les statistiques d'assiduite par etudiant et l'evolution par seance cloturee."""
    closed_count_row = query_all(
        "SELECT COUNT(*) AS total FROM seances WHERE statut_seance = 'CLOTUREE'"
    )
    seances_cloturees = closed_count_row[0]["total"] if closed_count_row else 0

    rows = query_all(
        """
        SELECT e.id AS etudiant_id, e.cne, e.nom, e.prenom, e.uid_rfid,
               COALESCE(SUM(CASE WHEN s.id IS NOT NULL AND m.statut = 'A_L_HEURE' THEN 1 ELSE 0 END), 0) AS a_heure,
               COALESCE(SUM(CASE WHEN s.id IS NOT NULL AND m.statut = 'EN_RETARD' THEN 1 ELSE 0 END), 0) AS en_retard,
               COALESCE(SUM(CASE WHEN s.id IS NOT NULL AND m.statut = 'ABSENT' AND COALESCE(m.justifie, 0) = 0 THEN 1 ELSE 0 END), 0) AS absents,
               COALESCE(SUM(CASE WHEN s.id IS NOT NULL AND m.statut = 'ABSENT' AND COALESCE(m.justifie, 0) = 1 THEN 1 ELSE 0 END), 0) AS justifies,
               COALESCE(SUM(CASE WHEN s.id IS NOT NULL AND m.statut = 'EN_RETARD' THEN COALESCE(m.duree_retard_sec, 0) ELSE 0 END), 0) AS retard_total_sec
        FROM etudiants e
        LEFT JOIN emargements m ON m.etudiant_id = e.id
        LEFT JOIN seances s ON s.id = m.seance_id AND s.statut_seance = 'CLOTUREE'
        GROUP BY e.id
        ORDER BY e.nom, e.prenom
        """
    )

    etudiants_stats = []
    for r in rows:
        seances_suivies = r["a_heure"] + r["en_retard"] + r["absents"] + r["justifies"]
        presents_valides = r["a_heure"] + r["en_retard"] + r["justifies"]
        taux = round((presents_valides / seances_suivies) * 100, 1) if seances_suivies > 0 else None
        retard_min = round(r["retard_total_sec"] / 60, 1)
        a_risque = (r["absents"] >= 3) or (taux is not None and taux < 75.0)
        attention = (not a_risque) and (r["absents"] >= 1 or r["en_retard"] >= 2)
        alerte = "A_RISQUE" if a_risque else ("ATTENTION" if attention else "ASSIDU")

        etudiants_stats.append({
            "etudiant_id": r["etudiant_id"],
            "cne": r["cne"],
            "nom": r["nom"],
            "prenom": r["prenom"],
            "uid_rfid": r["uid_rfid"],
            "seances_suivies": seances_suivies,
            "a_heure": r["a_heure"],
            "en_retard": r["en_retard"],
            "absents": r["absents"],
            "justifies": r["justifies"],
            "retard_total_sec": r["retard_total_sec"],
            "retard_total_min": retard_min,
            "taux_presence": taux,
            "alerte": alerte,
        })

    evolution_rows = query_all(
        """
        SELECT s.id, s.titre, s.date_seance, s.heure_debut,
               COALESCE(SUM(CASE WHEN m.statut IN ('A_L_HEURE', 'EN_RETARD') THEN 1 ELSE 0 END), 0) AS presents,
               COALESCE(SUM(CASE WHEN m.statut = 'ABSENT' AND COALESCE(m.justifie, 0) = 1 THEN 1 ELSE 0 END), 0) AS justifies,
               COUNT(m.id) AS total
        FROM seances s
        LEFT JOIN emargements m ON m.seance_id = s.id
        WHERE s.statut_seance = 'CLOTUREE'
        GROUP BY s.id
        ORDER BY s.id DESC
        LIMIT 10
        """
    )
    evolution = []
    for ev in reversed(evolution_rows):
        tot = ev["total"]
        pres = ev["presents"]
        taux_ev = round((pres / tot) * 100, 1) if tot > 0 else 0.0
        evolution.append({
            "id": ev["id"],
            "titre": ev["titre"],
            "date_seance": ev["date_seance"],
            "presents": pres,
            "justifies": ev["justifies"],
            "total": tot,
            "taux": taux_ev,
        })

    return {
        "seances_cloturees": seances_cloturees,
        "etudiants": etudiants_stats,
        "evolution": evolution,
    }


def justify_absence(seance_id, etudiant_id, justifie, motif):
    """Marque ou annule la justification d'une absence pour une seance."""
    with closing(get_connection()) as conn:
        row = conn.execute(
            "SELECT id, statut FROM emargements WHERE seance_id = ? AND etudiant_id = ?",
            (seance_id, etudiant_id),
        ).fetchone()
        if not row:
            return False, "Emargement introuvable"
        if row["statut"] != "ABSENT":
            return False, "Seule une absence peut etre justifiee"
        conn.execute(
            "UPDATE emargements SET justifie = ?, motif_justification = ? WHERE id = ?",
            (1 if justifie else 0, motif if justifie else "", row["id"]),
        )
        conn.commit()
    return True, "Absence justifiee" if justifie else "Justification annulee"


class AttendanceHandler(BaseHTTPRequestHandler):
    def log_message(self, format, *args):
        pass

    def send_response_data(self, code, body, content_type="application/json; charset=utf-8", extra_headers=()):
        if isinstance(body, (dict, list)):
            body = json.dumps(body, ensure_ascii=False)
        data = body.encode("utf-8") if isinstance(body, str) else body

        self.send_response(code)
        self.send_header("Content-Type", content_type)
        self.send_header("Content-Length", str(len(data)))
        self.send_header("Cache-Control", "no-store")
        for key, value in extra_headers:
            self.send_header(key, value)
        self.end_headers()
        self.wfile.write(data)

    def is_authenticated(self):
        cookie_header = self.headers.get("Cookie", "")
        now = time.time()
        for part in cookie_header.split(";"):
            key, _, val = part.strip().partition("=")
            if key == "token" and TOKENS.get(val, 0) > now:
                return True
        return False

    def read_json_body(self):
        length = int(self.headers.get("Content-Length") or 0)
        if length <= 0:
            return {}
        try:
            return json.loads(self.rfile.read(length))
        except ValueError:
            return {}

    def do_GET(self):
        path = urlparse(self.path).path

        if path in ("/", "/index.html"):
            index_path = os.path.join(BASE_DIR, "index.html")
            with open(index_path, "rb") as f:
                return self.send_response_data(200, f.read(), "text/html; charset=utf-8")

        if path == "/api/health":
            return self.send_response_data(200, {"status": "ok"})

        if not self.is_authenticated():
            return self.send_response_data(401, {"error": "Authentification requise"})

        if path == "/api/seances":
            seances = query_all(
                """
                SELECT s.id, s.titre, s.date_seance, s.heure_debut, s.statut_seance,
                       COALESCE(SUM(m.statut = 'A_L_HEURE'), 0) AS a_heure,
                       COALESCE(SUM(m.statut = 'EN_RETARD'), 0) AS retard,
                       COALESCE(SUM(m.statut = 'ABSENT' AND COALESCE(m.justifie, 0) = 0), 0) AS absent,
                       COALESCE(SUM(m.statut = 'ABSENT' AND COALESCE(m.justifie, 0) = 1), 0) AS justifie
                FROM seances s
                LEFT JOIN emargements m ON m.seance_id = s.id
                GROUP BY s.id
                ORDER BY s.id DESC
                LIMIT 30
                """
            )
            return self.send_response_data(200, seances)

        if path == "/api/statistiques":
            return self.send_response_data(200, get_global_stats())

        if path == "/api/export/bilan.csv":
            stats = get_global_stats()
            output = io.StringIO()
            writer = csv.writer(output, delimiter=";")
            writer.writerow([
                "CNE", "Nom", "Prenom", "UID", "Seances",
                "A l'heure", "En retard", "Retard total (min)",
                "Absences", "Justifiees", "Taux presence (%)", "Statut"
            ])
            for st in stats["etudiants"]:
                writer.writerow([
                    st["cne"],
                    st["nom"],
                    st["prenom"],
                    st["uid_rfid"],
                    st["seances_suivies"],
                    st["a_heure"],
                    st["en_retard"],
                    st["retard_total_min"],
                    st["absents"],
                    st["justifies"],
                    "" if st["taux_presence"] is None else st["taux_presence"],
                    st["alerte"],
                ])
            return self.send_response_data(
                200,
                "\ufeff" + output.getvalue(),
                "text/csv; charset=utf-8",
                [("Content-Disposition", 'attachment; filename="bilan_presence_global.csv"')],
            )

        if path == "/api/etudiants":
            etudiants = query_all(
                "SELECT cne, nom, prenom, uid_rfid FROM etudiants ORDER BY nom, prenom"
            )
            return self.send_response_data(200, etudiants)

        if path == "/api/logs":
            logs = query_all(
                "SELECT uid_tente, type_alerte, date_heure FROM logs_securite ORDER BY id DESC LIMIT 50"
            )
            return self.send_response_data(200, logs)

        if path == "/api/borne":
            ts = LAST_DEVICE_EVENT["timestamp"]
            connected = ts > 0 and (time.time() - ts) < 300
            last_time = datetime.fromtimestamp(ts).strftime("%H:%M:%S") if ts > 0 else None
            return self.send_response_data(
                200,
                {
                    "connected": connected,
                    "seen": ts > 0,
                    "last_uid": LAST_DEVICE_EVENT["uid"],
                    "last_status": LAST_DEVICE_EVENT["status"],
                    "last_time": last_time,
                },
            )

        match = re.fullmatch(r"/api/seance/(\d+)", path)
        if match:
            details = get_session_details(int(match.group(1)))
            if not details:
                return self.send_response_data(404, {"error": "Seance introuvable"})
            return self.send_response_data(200, details)

        match = re.fullmatch(r"/api/export/(\d+)\.csv", path)
        if match:
            seance_id = int(match.group(1))
            details = get_session_details(seance_id)
            if not details:
                return self.send_response_data(404, {"error": "Seance introuvable"})

            output = io.StringIO()
            writer = csv.writer(output, delimiter=";")
            writer.writerow(["CNE", "Nom", "Prenom", "Statut", "Heure scan", "Retard (s)"])
            for row in details["liste"]:
                writer.writerow([
                    row["cne"],
                    row["nom"],
                    row["prenom"],
                    row["statut"],
                    row["heure_scan"] or "",
                    row["retard_sec"],
                ])
            filename = f"presence_seance_{seance_id}.csv"
            return self.send_response_data(
                200,
                "\ufeff" + output.getvalue(),
                "text/csv; charset=utf-8",
                [("Content-Disposition", f'attachment; filename="{filename}"')],
            )

        return self.send_response_data(404, {"error": "Route introuvable"})

    def do_POST(self):
        path = urlparse(self.path).path
        data = self.read_json_body()

        if path == "/api/login":
            password = str(data.get("password", ""))
            if hmac.compare_digest(password, PASSWORD):
                token = secrets.token_hex(24)
                TOKENS[token] = time.time() + SESSION_TTL
                print("[LOGIN] Enseignant connecte", flush=True)
                cookie = f"token={token}; Path=/; HttpOnly; SameSite=Strict; Max-Age={SESSION_TTL}"
                return self.send_response_data(200, {"ok": True}, extra_headers=[("Set-Cookie", cookie)])
            time.sleep(1)
            return self.send_response_data(401, {"error": "Mot de passe incorrect"})

        if path == "/api/logout":
            cookie_header = self.headers.get("Cookie", "")
            for part in cookie_header.split(";"):
                key, _, val = part.strip().partition("=")
                if key == "token":
                    TOKENS.pop(val, None)
            return self.send_response_data(
                200,
                {"ok": True},
                extra_headers=[("Set-Cookie", "token=; Path=/; HttpOnly; SameSite=Strict; Max-Age=0")],
            )

        if path == "/api/scan":
            device_key = self.headers.get("X-Device-Key", "")
            if not hmac.compare_digest(device_key, DEVICE_KEY):
                return self.send_response_data(401, {"error": "Cle d'appareil invalide"})

            uid = str(data.get("uid", "")).strip().upper()
            if not re.fullmatch(r"[0-9A-Z]{4,20}", uid):
                return self.send_response_data(400, {"error": "UID invalide"})

            pir_value = data.get("pir")
            if pir_value is None:
                pir_value = data.get("pir_detecte")
            if pir_value is False:
                LAST_DEVICE_EVENT.update({"timestamp": time.time(), "uid": uid, "status": "IGNORE"})
                return self.send_response_data(
                    200,
                    {"status": "IGNORE", "nom": "", "message": "Aucun mouvement detecte par le PIR"},
                )

            status_code, nom, message = process_scan(uid)
            LAST_DEVICE_EVENT.update({"timestamp": time.time(), "uid": uid, "status": status_code})
            print(f"[SCAN] {uid} -> {status_code} ({nom or '-'})", flush=True)
            return self.send_response_data(
                200,
                {"status": status_code, "nom": nom, "message": message},
            )

        if not self.is_authenticated():
            return self.send_response_data(401, {"error": "Authentification requise"})

        if path == "/api/seance/start":
            titre = str(data.get("titre", "")).strip()[:100] or "Seance IoT"
            ok, msg = start_session(titre)
            print(f"[SEANCE] Demarree : {titre}", flush=True)
            return self.send_response_data(200, {"ok": ok, "msg": msg})

        if path == "/api/seance/close":
            ok, msg = close_session()
            print(f"[SEANCE] {msg}", flush=True)
            return self.send_response_data(200, {"ok": ok, "msg": msg})

        if path == "/api/etudiants":
            uid_rfid = str(data.get("uid_rfid", "")).strip().upper()
            cne = str(data.get("cne", "")).strip()
            nom = str(data.get("nom", "")).strip().upper()
            prenom = str(data.get("prenom", "")).strip()

            if not all([uid_rfid, cne, nom, prenom]):
                return self.send_response_data(400, {"error": "Tous les champs sont obligatoires"})
            if not re.fullmatch(r"[0-9A-Z]{4,20}", uid_rfid):
                return self.send_response_data(400, {"error": "Format UID invalide (4 a 20 caracteres alphanumeriques)"})

            try:
                with closing(get_connection()) as conn:
                    conn.execute(
                        "INSERT INTO etudiants (uid_rfid, cne, nom, prenom) VALUES (?, ?, ?, ?)",
                        (uid_rfid, cne, nom, prenom),
                    )
                    conn.commit()
            except sqlite3.IntegrityError:
                return self.send_response_data(409, {"error": "UID ou CNE deja enregistre"})

            print(f"[+] Etudiant ajoute : {nom} {prenom} ({uid_rfid})", flush=True)
            return self.send_response_data(200, {"ok": True})

        if path == "/api/emargement/justifier":
            try:
                seance_id = int(data.get("seance_id"))
                etudiant_id = int(data.get("etudiant_id"))
            except (TypeError, ValueError):
                return self.send_response_data(400, {"error": "Identifiants invalides"})

            justifie = bool(data.get("justifie", True))
            motif = str(data.get("motif", "")).strip()[:120]
            ok, msg = justify_absence(seance_id, etudiant_id, justifie, motif)
            if not ok:
                return self.send_response_data(400, {"error": msg})
            print(f"[JUSTIF] Seance {seance_id} | Etudiant {etudiant_id} -> {msg}", flush=True)
            return self.send_response_data(200, {"ok": True, "msg": msg})

        return self.send_response_data(404, {"error": "Route introuvable"})


if __name__ == "__main__":
    init_db()
    print(f"Base de donnees : {DB_PATH}")
    print(f"Dashboard local : http://localhost:{PORT}")
    print(f"Mot de passe    : {PASSWORD}")
    ThreadingHTTPServer(("0.0.0.0", PORT), AttendanceHandler).serve_forever()
