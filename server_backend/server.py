#!/usr/bin/env python3
"""Người Bạn Đồng Hành - Sync Server (FastAPI + SQLite).

Chạy:  python server.py            (mặc định 0.0.0.0:8080)
Khóa:  NBDH_PARENT_KEY (phụ huynh), NBDH_AGENT_KEY (máy trẻ)
Phục vụ luôn giao diện Parent Web trong ../parent_web.

Quyền riêng tư: chỉ lưu TỔNG THỜI LƯỢNG theo (ngày, tên tiến trình, nhóm).
Không URL, không ảnh chụp, không phím gõ. Dữ liệu > 90 ngày bị xóa tự động.
"""
import hmac
import json
import os
import random
import sqlite3
import threading
import time
from contextlib import closing
from datetime import date, datetime, timedelta
from pathlib import Path
from typing import List, Literal

from fastapi import Depends, FastAPI, Header, HTTPException
from fastapi.staticfiles import StaticFiles
from pydantic import BaseModel, Field

BASE = Path(__file__).resolve().parent
WEB_DIR = BASE.parent / "parent_web"
DB_PATH = os.environ.get("NBDH_DB", str(BASE / "server.db"))
PARENT_KEY = os.environ.get("NBDH_PARENT_KEY", "parent-secret")
AGENT_KEY = os.environ.get("NBDH_AGENT_KEY", "agent-secret")
PORT = int(os.environ.get("NBDH_PORT", "8080"))
RETENTION_DAYS = 90
CATS = ("study", "leisure", "game")

DEFAULT_CATEGORY_MAP = {
    # Học tập / công cụ làm việc (trình duyệt tính là học tập vì không đọc URL)
    "winword.exe": "study", "excel.exe": "study", "powerpnt.exe": "study", "onenote.exe": "study",
    "notepad.exe": "study", "calc.exe": "study", "code.exe": "study", "devenv.exe": "study",
    "chrome.exe": "study", "msedge.exe": "study", "firefox.exe": "study", "acrobat.exe": "study",
    "teams.exe": "study", "zoom.exe": "study", "python.exe": "study", "pycharm64.exe": "study",
    # Giải trí
    "spotify.exe": "leisure", "vlc.exe": "leisure", "discord.exe": "leisure", "netflix.exe": "leisure",
    "telegram.exe": "leisure", "zalo.exe": "leisure", "tiktok.exe": "leisure",
    # Game
    "steam.exe": "game", "epicgameslauncher.exe": "game", "leagueclient.exe": "game",
    "valorant.exe": "game", "minecraft.exe": "game", "javaw.exe": "game", "robloxplayerbeta.exe": "game",
    "genshinimpact.exe": "game", "fortniteclient-win64-shipping.exe": "game",
}

WEB_CATEGORIES = {
    "adult": ["pornhub.com", "xvideos.com", "xnxx.com", "xhamster.com", "redtube.com", "youporn.com", "onlyfans.com"],
    "gambling": ["bet365.com", "1xbet.com", "w88.com", "fb88.com", "188bet.com", "pokerstars.com", "draftkings.com", "stake.com"],
    "social": ["facebook.com", "instagram.com", "tiktok.com", "twitter.com", "x.com", "snapchat.com", "reddit.com"],
    "webgame": ["miniclip.com", "poki.com", "y8.com", "crazygames.com", "friv.com", "kongregate.com",
                "addictinggames.com", "demo.nbdh.test"],  # demo.nbdh.test: tên miền thử nghiệm cho buổi demo
}

DEFAULT_SETTINGS = {
    "daily_limit_min": "180", "leisure_limit_min": "60", "allowed_start": "6", "allowed_end": "21",
    "safesearch": "1", "web_categories": json.dumps({"adult": True, "gambling": True, "social": False, "webgame": False}),
    "bonus_day": "", "bonus_min": "0",
}

SCHEMA = """
CREATE TABLE IF NOT EXISTS settings(key TEXT PRIMARY KEY, value TEXT NOT NULL);
CREATE TABLE IF NOT EXISTS app_rules(
  id INTEGER PRIMARY KEY AUTOINCREMENT, app_name TEXT NOT NULL DEFAULT '', sha256 TEXT NOT NULL DEFAULT '',
  is_blocked INTEGER NOT NULL DEFAULT 0, start_hour INTEGER NOT NULL DEFAULT 0, end_hour INTEGER NOT NULL DEFAULT 24,
  require_sig INTEGER NOT NULL DEFAULT 0, category TEXT NOT NULL DEFAULT '', enabled INTEGER NOT NULL DEFAULT 1);
CREATE TABLE IF NOT EXISTS requests(
  id INTEGER PRIMARY KEY AUTOINCREMENT, type TEXT NOT NULL, app_name TEXT NOT NULL DEFAULT '',
  sha256 TEXT NOT NULL DEFAULT '', minutes INTEGER NOT NULL DEFAULT 0, reason TEXT NOT NULL DEFAULT '',
  status TEXT NOT NULL DEFAULT 'pending', created_at INTEGER NOT NULL, decided_at INTEGER);
CREATE TABLE IF NOT EXISTS app_usage(
  day TEXT NOT NULL, app TEXT NOT NULL, category TEXT NOT NULL, seconds INTEGER NOT NULL DEFAULT 0,
  PRIMARY KEY(day, app, category));
"""

# ---------------------------------------------------------------- DB helpers
def conn():
    c = sqlite3.connect(DB_PATH, timeout=10)
    c.row_factory = sqlite3.Row
    return c


def qall(sql, args=()):
    with closing(conn()) as c:
        return [dict(r) for r in c.execute(sql, args).fetchall()]


def qone(sql, args=()):
    rows = qall(sql, args)
    return rows[0] if rows else None


def exec_(sql, args=()):
    with closing(conn()) as c:
        cur = c.execute(sql, args)
        c.commit()
        return cur.lastrowid


def init_db():
    with closing(conn()) as c:
        c.executescript(SCHEMA)
        for k, v in DEFAULT_SETTINGS.items():
            c.execute("INSERT OR IGNORE INTO settings(key,value) VALUES(?,?)", (k, v))
        c.commit()


def get_setting(key):
    r = qone("SELECT value FROM settings WHERE key=?", (key,))
    return r["value"] if r else DEFAULT_SETTINGS.get(key, "")


def set_setting(key, value):
    exec_("INSERT INTO settings(key,value) VALUES(?,?) ON CONFLICT(key) DO UPDATE SET value=excluded.value", (key, str(value)))


def today_str():
    return date.today().isoformat()


_last_purge = 0.0
_purge_lock = threading.Lock()


def purge_old(force=False):
    """Xóa dữ liệu cũ hơn 90 ngày (chạy lúc khởi động và tối đa 1 lần/giờ)."""
    global _last_purge
    with _purge_lock:
        if not force and time.time() - _last_purge < 3600:
            return
        _last_purge = time.time()
    cutoff = (date.today() - timedelta(days=RETENTION_DAYS)).isoformat()
    exec_("DELETE FROM app_usage WHERE day < ?", (cutoff,))
    exec_("DELETE FROM requests WHERE status != 'pending' AND created_at < ?",
          (int(time.time()) - RETENTION_DAYS * 86400,))


def bonus_today():
    return int(get_setting("bonus_min") or 0) if get_setting("bonus_day") == today_str() else 0


def add_bonus(minutes):
    if get_setting("bonus_day") != today_str():
        set_setting("bonus_day", today_str())
        set_setting("bonus_min", 0)
    set_setting("bonus_min", int(get_setting("bonus_min") or 0) + minutes)


def usage_today():
    rows = qall("SELECT category, SUM(seconds) s FROM app_usage WHERE day=? GROUP BY category", (today_str(),))
    total = sum(r["s"] for r in rows)
    leisure = sum(r["s"] for r in rows if r["category"] in ("leisure", "game"))
    return int(total), int(leisure)


# ---------------------------------------------------------------- Auth
def role(x_api_key: str = Header(default="")):
    if hmac.compare_digest(x_api_key.encode(), PARENT_KEY.encode()):
        return "parent"
    if hmac.compare_digest(x_api_key.encode(), AGENT_KEY.encode()):
        return "agent"
    raise HTTPException(401, "Sai hoặc thiếu X-Api-Key")


def need_parent(r: str = Depends(role)):
    if r != "parent":
        raise HTTPException(403, "Chỉ phụ huynh được phép")
    return r


def need_agent(r: str = Depends(role)):
    if r != "agent":
        raise HTTPException(403, "Chỉ Child Agent được phép")
    return r


# ---------------------------------------------------------------- Models
class RuleIn(BaseModel):
    appName: str = Field("", max_length=120)
    sha256: str = Field("", max_length=64)
    isBlocked: bool = False
    startHour: int = Field(0, ge=0, le=24)
    endHour: int = Field(24, ge=0, le=24)
    requireValidSignature: bool = False
    category: str = ""
    enabled: bool = True


class RequestIn(BaseModel):
    type: Literal["time", "app"]
    appName: str = Field("", max_length=120)
    sha256: str = Field("", max_length=64)
    minutes: int = Field(0, ge=0, le=240)
    reason: str = Field("", max_length=500)


class UsageItem(BaseModel):
    app: str = Field(min_length=1, max_length=100)
    category: str = "leisure"
    seconds: int = Field(ge=0, le=3600)


class UsageIn(BaseModel):
    items: List[UsageItem] = Field(max_length=300)


class SettingsIn(BaseModel):
    dailyLimitMin: int = Field(ge=0, le=1440)
    leisureLimitMin: int = Field(ge=0, le=1440)
    allowedStart: int = Field(ge=0, le=24)
    allowedEnd: int = Field(ge=0, le=24)


class WebFilterIn(BaseModel):
    categories: dict[str, bool]
    safeSearch: bool = True


def rule_out(r):
    return {"id": r["id"], "appName": r["app_name"], "sha256": r["sha256"], "isBlocked": bool(r["is_blocked"]),
            "startHour": r["start_hour"], "endHour": r["end_hour"], "requireValidSignature": bool(r["require_sig"]),
            "category": r["category"], "enabled": bool(r["enabled"])}


def clean_rule(r: RuleIn):
    name = r.appName.strip().lower()
    sha = r.sha256.strip().lower()
    if sha and (len(sha) != 64 or any(ch not in "0123456789abcdef" for ch in sha)):
        raise HTTPException(422, "SHA-256 phải gồm 64 ký tự hex")
    if not name and not sha:
        raise HTTPException(422, "Cần appName hoặc sha256")
    if r.category not in ("",) + CATS:
        raise HTTPException(422, "category phải là study/leisure/game hoặc rỗng")
    return name, sha


def req_out(r):
    return {"id": r["id"], "type": r["type"], "appName": r["app_name"], "sha256": r["sha256"], "minutes": r["minutes"],
            "reason": r["reason"], "status": r["status"], "createdAt": r["created_at"], "decidedAt": r["decided_at"]}


# ---------------------------------------------------------------- App
init_db()
purge_old(force=True)
app = FastAPI(title="Người Bạn Đồng Hành - Sync Server")


@app.get("/api/ping")
def ping():
    return {"ok": True, "time": int(time.time())}


@app.get("/api/policy")
def get_policy(_: str = Depends(need_agent)):
    cats = json.loads(get_setting("web_categories"))
    domains = sorted({d for k, lst in WEB_CATEGORIES.items() if cats.get(k) for d in lst})
    rules = [rule_out(r) for r in qall("SELECT * FROM app_rules WHERE enabled=1")]
    cmap = dict(DEFAULT_CATEGORY_MAP)
    for r in rules:
        if r["category"] and r["appName"]:
            cmap[r["appName"]] = r["category"]
    total, leisure = usage_today()
    recent = qall("SELECT * FROM requests WHERE status!='pending' AND decided_at>=? ORDER BY decided_at DESC LIMIT 10",
                  (int(time.time()) - 3600,))
    return {
        "dailyLimitMin": int(get_setting("daily_limit_min")), "leisureLimitMin": int(get_setting("leisure_limit_min")),
        "bonusMin": bonus_today(), "todaySec": total, "leisureSec": leisure,
        "allowedStart": int(get_setting("allowed_start")), "allowedEnd": int(get_setting("allowed_end")),
        "safeSearch": get_setting("safesearch") == "1", "blockedDomains": domains, "appRules": rules,
        "categoryMap": cmap,
        "decisions": [{"id": r["id"], "status": r["status"], "type": r["type"], "appName": r["app_name"],
                       "minutes": r["minutes"]} for r in recent],
    }


@app.post("/api/usage")
def post_usage(body: UsageIn, _: str = Depends(need_agent)):
    day = today_str()
    with closing(conn()) as c:
        for it in body.items:
            cat = it.category if it.category in CATS else "leisure"
            c.execute("INSERT INTO app_usage(day,app,category,seconds) VALUES(?,?,?,?) "
                      "ON CONFLICT(day,app,category) DO UPDATE SET seconds=seconds+excluded.seconds",
                      (day, it.app.strip().lower()[:100], cat, it.seconds))
        c.commit()
    purge_old()
    return {"ok": True}


@app.post("/api/request")
def post_request(body: RequestIn, _: str = Depends(need_agent)):
    if body.type == "app" and not (body.appName.strip() or body.sha256.strip()):
        raise HTTPException(422, "Cần tên ứng dụng")
    if qone("SELECT COUNT(*) n FROM requests WHERE status='pending'")["n"] >= 50:
        raise HTTPException(429, "Đang có quá nhiều yêu cầu chờ duyệt")
    minutes = body.minutes if body.type == "time" else 0
    rid = exec_("INSERT INTO requests(type,app_name,sha256,minutes,reason,created_at) VALUES(?,?,?,?,?,?)",
                (body.type, body.appName.strip().lower(), body.sha256.strip().lower(), minutes,
                 body.reason.strip(), int(time.time())))
    return {"ok": True, "id": rid}


@app.get("/api/requests")
def list_requests(status: str = "all", _: str = Depends(need_parent)):
    if status == "pending":
        rows = qall("SELECT * FROM requests WHERE status='pending' ORDER BY id DESC")
    else:
        rows = qall("SELECT * FROM requests ORDER BY (status='pending') DESC, id DESC LIMIT 60")
    return [req_out(r) for r in rows]


def decide(rid: int, approve: bool):
    r = qone("SELECT * FROM requests WHERE id=?", (rid,))
    if not r:
        raise HTTPException(404, "Không có yêu cầu này")
    if r["status"] != "pending":
        raise HTTPException(409, "Yêu cầu đã được xử lý")
    if approve:
        if r["type"] == "time":
            add_bonus(r["minutes"] or 15)
        else:
            exec_("UPDATE app_rules SET is_blocked=0, start_hour=0, end_hour=24 "
                  "WHERE (sha256!='' AND sha256=?) OR (app_name!='' AND app_name=?)", (r["sha256"], r["app_name"]))
    exec_("UPDATE requests SET status=?, decided_at=? WHERE id=?",
          ("approved" if approve else "denied", int(time.time()), rid))
    return req_out(qone("SELECT * FROM requests WHERE id=?", (rid,)))


@app.post("/api/requests/{rid}/approve")
def approve(rid: int, _: str = Depends(need_parent)):
    return decide(rid, True)


@app.post("/api/requests/{rid}/deny")
def deny(rid: int, _: str = Depends(need_parent)):
    return decide(rid, False)


@app.get("/api/rules")
def list_rules(_: str = Depends(need_parent)):
    return [rule_out(r) for r in qall("SELECT * FROM app_rules ORDER BY id")]


@app.post("/api/rules")
def create_rule(r: RuleIn, _: str = Depends(need_parent)):
    name, sha = clean_rule(r)
    rid = exec_("INSERT INTO app_rules(app_name,sha256,is_blocked,start_hour,end_hour,require_sig,category,enabled) "
                "VALUES(?,?,?,?,?,?,?,?)", (name, sha, int(r.isBlocked), r.startHour, r.endHour,
                                           int(r.requireValidSignature), r.category, int(r.enabled)))
    return rule_out(qone("SELECT * FROM app_rules WHERE id=?", (rid,)))


@app.put("/api/rules/{rid}")
def update_rule(rid: int, r: RuleIn, _: str = Depends(need_parent)):
    name, sha = clean_rule(r)
    if not qone("SELECT id FROM app_rules WHERE id=?", (rid,)):
        raise HTTPException(404, "Không có luật này")
    exec_("UPDATE app_rules SET app_name=?,sha256=?,is_blocked=?,start_hour=?,end_hour=?,require_sig=?,category=?,enabled=? "
          "WHERE id=?", (name, sha, int(r.isBlocked), r.startHour, r.endHour, int(r.requireValidSignature),
                         r.category, int(r.enabled), rid))
    return rule_out(qone("SELECT * FROM app_rules WHERE id=?", (rid,)))


@app.delete("/api/rules/{rid}")
def delete_rule(rid: int, _: str = Depends(need_parent)):
    exec_("DELETE FROM app_rules WHERE id=?", (rid,))
    return {"ok": True}


@app.get("/api/webfilter")
def get_webfilter(_: str = Depends(need_parent)):
    cats = json.loads(get_setting("web_categories"))
    return {"categories": {k: bool(cats.get(k)) for k in WEB_CATEGORIES}, "safeSearch": get_setting("safesearch") == "1",
            "domainCounts": {k: len(v) for k, v in WEB_CATEGORIES.items()}}


@app.put("/api/webfilter")
def put_webfilter(b: WebFilterIn, _: str = Depends(need_parent)):
    set_setting("web_categories", json.dumps({k: bool(b.categories.get(k)) for k in WEB_CATEGORIES}))
    set_setting("safesearch", "1" if b.safeSearch else "0")
    return get_webfilter()


@app.get("/api/settings")
def get_settings(_: str = Depends(need_parent)):
    return {"dailyLimitMin": int(get_setting("daily_limit_min")), "leisureLimitMin": int(get_setting("leisure_limit_min")),
            "allowedStart": int(get_setting("allowed_start")), "allowedEnd": int(get_setting("allowed_end")),
            "bonusMin": bonus_today()}


@app.put("/api/settings")
def put_settings(s: SettingsIn, _: str = Depends(need_parent)):
    set_setting("daily_limit_min", s.dailyLimitMin)
    set_setting("leisure_limit_min", s.leisureLimitMin)
    set_setting("allowed_start", s.allowedStart)
    set_setting("allowed_end", s.allowedEnd)
    return get_settings()


@app.get("/api/dashboard")
def dashboard(_: str = Depends(need_parent)):
    total, leisure = usage_today()
    bonus = bonus_today()
    daily = int(get_setting("daily_limit_min"))
    leis_lim = int(get_setting("leisure_limit_min"))
    today = date.today()
    monday = today - timedelta(days=today.weekday())
    rows = {r["day"]: r["s"] for r in qall(
        "SELECT day, SUM(seconds) s FROM app_usage WHERE day BETWEEN ? AND ? GROUP BY day",
        (monday.isoformat(), (monday + timedelta(days=6)).isoformat()))}
    minutes = [round(rows.get((monday + timedelta(days=i)).isoformat(), 0) / 60, 1) for i in range(7)]
    start, end, hour = int(get_setting("allowed_start")), int(get_setting("allowed_end")), datetime.now().hour
    in_window = (start <= hour < end) if start < end else (hour >= start or hour < end) if start > end else True
    return {
        "usedMin": round(total / 60, 1), "dailyLimitMin": daily, "bonusMin": bonus,
        "effectiveLimitMin": daily + bonus if daily else 0,
        "leisureUsedMin": round(leisure / 60, 1), "leisureLimitMin": leis_lim,
        "leisureRemainingMin": max(0, round(leis_lim + bonus - leisure / 60, 1)) if leis_lim else None,
        "pendingRequests": qone("SELECT COUNT(*) n FROM requests WHERE status='pending'")["n"],
        "weekly": {"labels": ["T2", "T3", "T4", "T5", "T6", "T7", "CN"], "minutes": minutes},
        "schedule": {"start": start, "end": end, "nowHour": hour, "inWindow": in_window,
                     "status": "Đang trong khung giờ được dùng máy" if in_window else "Đang NGOÀI khung giờ được dùng máy"},
    }


@app.get("/api/reports")
def reports(days: int = 7, _: str = Depends(role)):
    """Dùng chung cho phụ huynh và trẻ (cả hai khóa đều được xem)."""
    days = max(1, min(days, RETENTION_DAYS))
    start = (date.today() - timedelta(days=days - 1)).isoformat()
    top = qall("SELECT app, category, SUM(seconds) s FROM app_usage WHERE day>=? GROUP BY app,category "
               "ORDER BY s DESC LIMIT 8", (start,))
    cats = {r["category"]: r["s"] for r in qall(
        "SELECT category, SUM(seconds) s FROM app_usage WHERE day>=? GROUP BY category", (start,))}
    total = sum(cats.values()) or 1
    return {
        "days": days,
        "topApps": [{"app": r["app"], "category": r["category"], "minutes": round(r["s"] / 60, 1)} for r in top],
        "categories": [{"category": c, "minutes": round(cats.get(c, 0) / 60, 1),
                        "percent": round(cats.get(c, 0) * 100 / total, 1)} for c in CATS],
    }


@app.post("/api/dev/seed")
def seed_demo(_: str = Depends(need_parent)):
    """Sinh dữ liệu mẫu 7 ngày để xem biểu đồ khi demo (chỉ khi NBDH_DEMO=1)."""
    if os.environ.get("NBDH_DEMO") != "1":
        raise HTTPException(403, "Đặt NBDH_DEMO=1 để bật tính năng này")
    apps = [("chrome.exe", "study"), ("winword.exe", "study"), ("spotify.exe", "leisure"),
            ("discord.exe", "leisure"), ("steam.exe", "game"), ("minecraft.exe", "game")]
    with closing(conn()) as c:
        for d in range(1, 7):
            day = (date.today() - timedelta(days=d)).isoformat()
            for a, cat in apps:
                c.execute("INSERT INTO app_usage(day,app,category,seconds) VALUES(?,?,?,?) "
                          "ON CONFLICT(day,app,category) DO UPDATE SET seconds=excluded.seconds",
                          (day, a, cat, random.randint(300, 4200)))
        c.commit()
    return {"ok": True}


if WEB_DIR.is_dir():
    app.mount("/", StaticFiles(directory=str(WEB_DIR), html=True), name="web")

if __name__ == "__main__":
    import uvicorn
    if PARENT_KEY == "parent-secret" or AGENT_KEY == "agent-secret":
        print("[!] Đang dùng khóa mặc định - hãy đặt NBDH_PARENT_KEY / NBDH_AGENT_KEY trước khi dùng thật.")
    print(f"[i] Parent Web: http://<IP-máy-này>:{PORT}/   (khóa phụ huynh: {PARENT_KEY})")
    uvicorn.run(app, host="0.0.0.0", port=PORT, log_level="info")
