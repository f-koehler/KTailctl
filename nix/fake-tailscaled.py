"""Stand-in for tailscaled with a made-up tailnet, for screenshots and trying out the UI.

Serves the part of the LocalAPI that KTailctl uses on the Unix socket given as the
only argument. Nothing is sent anywhere: pings are invented and file transfers are
paced to look real, with uploads discarded. "--self-check" tests the data.
"""

import getpass
import hashlib
import json
import math
import random
import socket
import socketserver
import sys
import time
from datetime import UTC, datetime, timedelta
from http.server import BaseHTTPRequestHandler
from typing import NotRequired, TypedDict, Unpack, cast, override
from urllib.parse import parse_qs, unquote, urlsplit

SUFFIX = "tail4f2a9.ts.net"
TRANSFER_BYTES_PER_SECOND = 3_000_000
START = time.time()
MIB = 1 << 20
FILES = "files/"


class GeoLocation(TypedDict):
    Country: str
    CountryCode: str
    City: str
    CityCode: str
    Latitude: float
    Longitude: float
    Priority: int


class PeerStatus(TypedDict):
    ID: str
    PublicKey: str
    HostName: str
    DNSName: str
    OS: str
    UserID: int
    TailscaleIPs: list[str]
    AllowedIPs: list[str]
    Tags: list[str]
    PrimaryRoutes: list[str]
    CurAddr: str
    Relay: str
    Created: str
    LastWrite: str
    LastSeen: str
    LastHandshake: str
    Online: bool
    ExitNodeOption: bool
    Active: bool
    TaildropTarget: int
    InNetworkMap: bool
    InMagicSock: bool
    InEngine: bool
    Location: NotRequired[GeoLocation]  # Mullvad nodes only
    # filled in for each status reply
    ExitNode: NotRequired[bool]
    RxBytes: NotRequired[int]
    TxBytes: NotRequired[int]


class Status(TypedDict):
    Version: str
    TUN: bool
    BackendState: str
    HaveNodeKey: bool
    TailscaleIPs: list[str]
    Self: PeerStatus
    MagicDNSSuffix: str
    CurrentTailnet: dict[str, object]
    Peer: dict[str, PeerStatus]
    ExitNodeStatus: NotRequired[dict[str, object]]


class Extras(TypedDict, total=False):
    rx: int
    tx: int
    tags: list[str]
    exit: bool
    routes: list[str]


class Node(TypedDict):
    status: PeerStatus
    latency: int
    derp: str
    rx: int
    tx: int


# name, OS, online, ping latency in ms, DERP region ("" = direct), extras
PEERS: list[tuple[str, str, bool, int, str, Extras]] = [
    ("workstation", "linux", True, 2, "", {"rx": 2_400_000, "tx": 350_000}),
    ("nas", "linux", True, 3, "", {"rx": 180_000, "tx": 5_200_000, "tags": ["server"]}),
    ("macbook-air", "macOS", True, 8, "", {"rx": 40_000, "tx": 25_000}),
    ("pixel-8", "android", True, 64, "fra", {}),
    ("iphone-15", "iOS", False, 0, "", {}),
    ("ipad", "iOS", False, 0, "", {}),
    ("gaming-pc", "windows", False, 0, "", {}),
    ("media-server", "linux", True, 4, "", {"tags": ["server"]}),
    (
        "home-router",
        "linux",
        True,
        12,
        "",
        {"exit": True, "routes": ["192.168.1.0/24"]},  # NOSONAR: made-up LAN
    ),
    ("vps-frankfurt", "linux", True, 27, "", {"exit": True, "tags": ["server"]}),
    ("build-runner", "linux", True, 31, "", {"tags": ["ci"]}),
]

# country code, country, city code, city, latitude, longitude
MULLVAD = [
    ("au", "Australia", "syd", "Sydney", -33.87, 151.21),
    ("ca", "Canada", "tor", "Toronto", 43.65, -79.38),
    ("ch", "Switzerland", "zrh", "Zurich", 47.37, 8.54),
    ("de", "Germany", "ber", "Berlin", 52.52, 13.40),
    ("de", "Germany", "fra", "Frankfurt", 50.11, 8.68),
    ("fr", "France", "par", "Paris", 48.86, 2.35),
    ("gb", "United Kingdom", "lon", "London", 51.51, -0.13),
    ("jp", "Japan", "tyo", "Tokyo", 35.68, 139.69),
    ("nl", "Netherlands", "ams", "Amsterdam", 52.37, 4.90),
    ("se", "Sweden", "sto", "Stockholm", 59.33, 18.07),
    ("us", "United States", "lax", "Los Angeles", 34.05, -118.24),
    ("us", "United States", "nyc", "New York", 40.71, -74.01),
]


def timestamp(**ago: float) -> str:
    return (datetime.now(UTC) - timedelta(**ago)).strftime("%Y-%m-%dT%H:%M:%SZ")


def transferred(rate: float, seconds: float, phase: float) -> int:
    """Bytes after some seconds at a wavy rate around the given one; never decreases."""
    total = rate * seconds
    for amplitude, period in ((0.6, 23), (0.35, 7)):
        w = 2 * math.pi / period
        total += (
            rate * amplitude / w * (math.cos(phase) - math.cos(w * seconds + phase))
        )
    return int(total)


def make_node(
    index: int,
    name: str,
    os: str,
    online: bool,
    latency: int = 0,
    derp: str = "",
    dns: str | None = None,
    **extra: Unpack[Extras],
) -> Node:
    ips = [
        f"100.{64 + index * 7 % 60}.{index * 37 % 250}.{index * 11 % 250 + 1}",
        f"fd7a:115c:a1e0::{index + 0x2A01:x}",
    ]
    exit_option = extra.get("exit", False)
    node: PeerStatus = {
        "ID": f"n{hashlib.sha256(name.encode()).hexdigest()[:10]}CNTRL",
        "PublicKey": "nodekey:" + hashlib.sha256(name.encode()).hexdigest(),
        "HostName": name,
        "DNSName": dns or f"{name}.{SUFFIX}.",
        "OS": os,
        "UserID": 1001,
        "TailscaleIPs": ips,
        "AllowedIPs": [f"{ips[0]}/32", f"{ips[1]}/128"]
        + (["0.0.0.0/0", "::/0"] if exit_option else []),
        "Tags": [f"tag:{tag}" for tag in extra.get("tags", [])],
        "PrimaryRoutes": extra.get("routes", []),
        "CurAddr": f"192.168.1.{20 + index}:41641" if online and not derp else "",
        "Relay": derp or "fra",
        "Created": timestamp(days=40 + index * 23),
        "LastWrite": timestamp(seconds=5),
        "LastSeen": "0001-01-01T00:00:00Z"
        if online
        else timestamp(hours=2 + index * index),
        "LastHandshake": timestamp(seconds=30),
        "Online": online,
        "ExitNodeOption": exit_option,
        "Active": online and "rx" in extra,
        "TaildropTarget": 1 if online else 5,  # available / offline
        "InNetworkMap": True,
        "InMagicSock": online,
        "InEngine": online,
    }
    return {
        "status": node,
        "latency": latency,
        "derp": derp,
        "rx": extra.get("rx", 0),
        "tx": extra.get("tx", 0),
    }


SELF = make_node(0, "thinkpad", "linux", True)
NODES = [make_node(i, *peer[:5], **peer[5]) for i, peer in enumerate(PEERS, 1)]
for i, (code, country, city_code, city, lat, lon) in enumerate(MULLVAD, len(NODES) + 1):
    name = f"{code}-{city_code}-wg-001"
    mullvad = make_node(
        i,
        name,
        "linux",
        True,
        35,
        dns=f"{name}.mullvad.ts.net.",
        exit=True,
        tags=["mullvad-exit-node"],
    )
    mullvad["status"]["Location"] = {
        "Country": country,
        "CountryCode": code.upper(),
        "City": city,
        "CityCode": city_code.upper(),
        "Latitude": lat,
        "Longitude": lon,
        "Priority": 100,
    }
    mullvad["status"]["TaildropTarget"] = 7  # unsupported
    NODES.append(mullvad)


def profile(ident: str, login: str, domain: str) -> dict[str, object]:
    return {
        "ID": ident,
        "Name": login,
        "Key": f"profile-{ident}",
        "NodeID": SELF["status"]["ID"],
        "ControlURL": "https://controlplane.tailscale.com",
        "NetworkProfile": {
            "MagicDNSName": SUFFIX,
            "DomainName": domain,
            "DisplayName": domain,
        },
        "UserProfile": {"ID": 1001, "LoginName": login, "DisplayName": "Alex Morgan"},
    }


PROFILES = [
    profile("a1f3", "alex@example.com", "example.com"),
    profile("7c0e", "alex@acme.example", "acme.example"),
]
STATE = {"profile": PROFILES[0]}
PREFS: dict[str, object] = {
    "ControlURL": "https://controlplane.tailscale.com",
    "WantRunning": True,
    "CorpDNS": True,
    "RouteAll": True,
    "ExitNodeID": "",
    "Hostname": "thinkpad",
    "OperatorUser": getpass.getuser(),
    "NetfilterMode": 2,
    # "tailscale up" only skips the login flow if somebody has logged in before
    "Config": {"UserProfile": {"LoginName": "alex@example.com"}},
}
# files waiting in the Taildrop inbox: name -> (size, time from which it is there)
INBOX = {"Trip itinerary.pdf": (24 * MIB, 0.0), "IMG_2041.jpg": (6 * MIB, 0.0)}


def status() -> Status:
    elapsed = time.time() - START + 600
    exit_node: dict[str, object] | None = None

    def current(index: int, node: Node) -> PeerStatus:
        peer = node["status"].copy()
        peer["ExitNode"] = peer["ID"] == PREFS["ExitNodeID"]
        peer["RxBytes"] = transferred(node["rx"], elapsed, index)
        peer["TxBytes"] = transferred(node["tx"], elapsed, index + 2)
        return peer

    peers: dict[str, PeerStatus] = {}
    for index, node in enumerate(NODES):
        peer = current(index, node)
        peers[peer["PublicKey"]] = peer
        if peer.get("ExitNode"):
            exit_node = {
                "ID": peer["ID"],
                "Online": True,
                "TailscaleIPs": peer["AllowedIPs"][:2],
            }
    result: Status = {
        "Version": "1.106.8",
        "TUN": True,
        "BackendState": "Running" if PREFS["WantRunning"] else "Stopped",
        "HaveNodeKey": True,
        "TailscaleIPs": SELF["status"]["TailscaleIPs"],
        "Self": {**SELF["status"], "HostName": str(PREFS["Hostname"] or "thinkpad")},
        "MagicDNSSuffix": SUFFIX,
        "CurrentTailnet": {
            "Name": "example.com",
            "MagicDNSSuffix": SUFFIX,
            "MagicDNSEnabled": True,
        },
        "Peer": peers,
    }
    if exit_node:
        result["ExitNodeStatus"] = exit_node
    return result


def ping(address: str) -> dict[str, object]:
    node = next((n for n in NODES if address in n["status"]["TailscaleIPs"]), None)
    if node is None:
        return {"IP": address, "Err": "no matching peer"}
    if not node["status"]["Online"]:
        time.sleep(30)  # longer than any timeout of the client
        return {"IP": address, "Err": "timeout"}
    latency = node["latency"] * random.uniform(0.9, 1.2) / 1000
    time.sleep(latency)
    result: dict[str, object] = {
        "IP": address,
        "NodeIP": address,
        "NodeName": node["status"]["HostName"],
        "LatencySeconds": latency,
    }
    if node["derp"]:
        return result | {"DERPRegionID": 4, "DERPRegionCode": node["derp"]}
    return result | {"Endpoint": node["status"]["CurAddr"]}


def inbox_files(wait: int) -> list[dict[str, object]]:
    """The files that have arrived, waiting up to wait seconds for the first one."""
    deadline = time.time() + wait
    while True:
        files: list[dict[str, object]] = [
            {"Name": n, "Size": s}
            for n, (s, since) in INBOX.items()
            if since <= time.time()
        ]
        if files or time.time() >= deadline:
            return files
        time.sleep(0.5)


class Handler(BaseHTTPRequestHandler):
    protocol_version: str = "HTTP/1.1"

    @override
    def log_message(self, format: str, *args: object) -> None:
        # deliberately silent: the client polls, which would flood the terminal
        pass

    def reply(self, body: object = None, code: int = 200) -> None:
        data = b"" if body is None else json.dumps(body).encode()
        self.send_response(code)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(data)))
        self.end_headers()
        _ = self.wfile.write(data)

    def body(self) -> bytes:
        if self.headers["Transfer-Encoding"] != "chunked":
            return self.rfile.read(int(self.headers["Content-Length"]))
        # Go streams JSON bodies like this, and http.server does not decode it
        data = b""
        while size := int(self.rfile.readline(), 16):
            data += self.rfile.read(size + 2)[:-2]
        _ = self.rfile.readline()
        return data

    def route(self) -> tuple[str, dict[str, list[str]]]:
        url = urlsplit(self.path)
        return url.path.removeprefix("/localapi/v0/"), parse_qs(url.query)

    def do_GET(self) -> None:
        path, query = self.route()
        if path == "status":
            self.reply(status())
        elif path == "prefs":
            self.reply(PREFS)
        elif path == "profiles/current":
            self.reply(STATE["profile"])
        elif path == "profiles/":
            self.reply(PROFILES)
        elif path == "suggest-exit-node":
            best = next(
                n["status"] for n in NODES if n["status"]["HostName"] == "de-fra-wg-001"
            )
            self.reply(
                {
                    "ID": best["ID"],
                    "Name": best["DNSName"],
                    "Location": best.get("Location"),
                }
            )
        elif path == "watch-ipn-bus":
            self.watch()
        elif path == FILES:
            self.reply(inbox_files(int(query.get("waitsec", ["0"])[0])))
        elif path.startswith(FILES) and unquote(path.removeprefix(FILES)) in INBOX:
            self.send_file(INBOX[unquote(path.removeprefix(FILES))][0])
        else:
            self.reply({"error": "not faked"}, 404)

    def watch(self) -> None:
        """Just enough for "tailscale up": report once the state is Running."""
        self.close_connection: bool = True
        self.send_response(200)
        self.end_headers()
        while not PREFS["WantRunning"]:
            time.sleep(0.1)
        _ = self.wfile.write(b'{"State":6}\n')
        time.sleep(5)

    def send_file(self, size: int) -> None:
        self.send_response(200)
        self.send_header("Content-Length", str(size))
        self.end_headers()
        chunk = bytes(1 << 16)
        for offset in range(0, size, len(chunk)):
            _ = self.wfile.write(chunk[: size - offset])
            time.sleep(len(chunk) / TRANSFER_BYTES_PER_SECOND)

    def do_PUT(self) -> None:
        if self.headers["Content-Length"] is None:  # an empty file
            _ = self.body()
        remaining = int(self.headers["Content-Length"] or 0)
        while remaining:
            read = len(self.rfile.read(min(remaining, 1 << 16)))
            if not read:
                return  # cancelled
            remaining -= read
            time.sleep(read / TRANSFER_BYTES_PER_SECOND)
        self.reply({})

    def do_PATCH(self) -> None:
        changes = cast(dict[str, object], json.loads(self.body()))
        PREFS.update(
            {key: value for key, value in changes.items() if changes.get(f"{key}Set")}
        )
        self.reply(PREFS)

    def do_POST(self) -> None:
        path, query = self.route()
        if path == "ping":
            self.reply(ping(query["ip"][0]))
        elif path == "check-prefs":
            _ = self.body()
            self.reply({})
        elif path.startswith("profiles/"):
            STATE["profile"] = next(
                (p for p in PROFILES if p["ID"] == path[9:]), STATE["profile"]
            )
            self.reply(code=204)
        else:
            self.reply({"error": "not faked"}, 404)

    def do_DELETE(self) -> None:
        name = unquote(self.route()[0].removeprefix(FILES))
        if name in INBOX:
            # comes back later, so that receiving can be tried again
            INBOX[name] = (INBOX[name][0], time.time() + 60)
        self.reply(code=204)


class Server(socketserver.ThreadingUnixStreamServer):
    daemon_threads: bool = True

    @override
    def handle_error(
        self,
        request: socket.socket | tuple[bytes, socket.socket],
        client_address: object,
    ) -> None:
        if not isinstance(sys.exception(), ConnectionError):  # the client gave up
            super().handle_error(request, client_address)


def self_check() -> None:
    peers = status()["Peer"]
    assert len(peers) == len(NODES), "two nodes share a key"
    ips = [ip for peer in peers.values() for ip in peer["TailscaleIPs"]]
    assert len(ips) == len(set(ips)), "two nodes share an address"
    counts = [transferred(1_000_000, second, 3) for second in range(100)]
    assert counts == sorted(counts), "traffic counters went backwards"


if __name__ == "__main__":
    if sys.argv[1] == "--self-check":
        self_check()
    else:
        with Server(sys.argv[1], Handler) as server:
            server.serve_forever()
