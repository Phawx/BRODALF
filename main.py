from lab import *
import hashlib, time, ctypes, traceback
print(sys.version); print(subprocess.run([sys.executable, "-m", "pip", "install", "libtorrent"], capture_output=True, text=True).stdout[-400:])
def h(p): return hashlib.sha256(Path(p).read_bytes()).hexdigest()[:16]
def times(p):
    k = ctypes.windll.kernel32; k.CreateFileW.restype = ctypes.c_void_p
    hd = k.CreateFileW(str(p), 0x80, 7, None, 3, 0x02000000, None); b = (ctypes.c_int64 * 5)()
    k.GetFileInformationByHandleEx(ctypes.c_void_p(hd), 0, b, 40); k.CloseHandle(ctypes.c_void_p(hd)); return b[2], b[3]
def main():
    import libtorrent as lt
    print("libtorrent", lt.__version__)
    seed = Path("C:/seed"); seed.mkdir(); (seed / "holiday.mp4").write_bytes(os.urandom(60_000_000))
    fs = lt.file_storage(); lt.add_files(fs, str(seed / "holiday.mp4")); t = lt.create_torrent(fs); lt.set_piece_hashes(t, str(seed)); ti = lt.torrent_info(t.generate())
    base = {"enable_dht": False, "enable_lsd": False, "enable_upnp": False, "enable_natpmp": False, "allow_multiple_connections_per_ip": True}
    a = lt.session({**base, "listen_interfaces": "127.0.0.1:6991"}); b = lt.session({**base, "listen_interfaces": "127.0.0.1:6992", "download_rate_limit": 4_000_000})
    DL = Path("C:/st/Downloads"); DL.mkdir(parents=True); DB = Path("C:/st/x.brodalf")
    ha = a.add_torrent({"ti": ti, "save_path": str(seed)}); hb = b.add_torrent({"ti": ti, "save_path": str(DL)})
    red, blue = Drive("Red"), Drive("Blue")
    cli("new", DB, DL); cli("target", DB, 2); cli("drive", DB, red.root, "Red", "--new"); cli("drive", DB, blue.root, "Blue", "--new")
    f = DL / "holiday.mp4"; hb.connect_peer(("127.0.0.1", 6991))
    for _ in range(120):
        s = hb.status()
        if s.progress > .4: break
        time.sleep(.25)
    print("downloaded", s.progress, "of it; size on disk", f.stat().st_size, times(f)); cli("backup", DB, red.root, blue.root, "--scan"); m = times(f)
    print("now", hb.status().progress)
    for _ in range(300):
        s = hb.status()
        if s.is_seeding: break
        time.sleep(.25)
    print("finished:", s.is_seeding); time.sleep(2); b.remove_torrent(hb); time.sleep(3); del b; time.sleep(3)
    print("whole:", h(f) == h(seed / "holiday.mp4"), "times then", m, "now", times(f))
    cli("backup", DB, red.root, blue.root, "--scan"); cli("need", DB)
    for d in (red, blue): print(d.label, "has the whole film:", any(h(p) == h(f) for p in Path(d.root, "BRODALF").rglob("*.mp4")))
    app = App(DB, wait=8); app.shot("T1"); app.close()
try: main()
except Exception: traceback.print_exc()
