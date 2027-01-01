from ui import *
import lab
# two drives, each at the same letter, one week after the other; the PC dies; only the older drive is at hand
files(); cli("new", db, S, P, quiet=True); cli("target", db, "2", quiet=True); cli("scan", db, quiet=True)
def drive(n): lab._given.clear(); d = Drive(n, fs="exfat", mb=700); print(n, d.letters); return d
red = drive("Red"); cli("drive", db, red.root, "Red", quiet=True); cli("backup", db, red.root, quiet=True); red.unplug()
blue = drive("Blue"); cli("drive", db, blue.root, "Blue", "--new", quiet=True); cli("backup", db, blue.root, quiet=True); blue.unplug()
attach(red); cli("backup", db, red.root, "--scan", quiet=True); red.unplug()
put(S/"novel.docx", "the last chapter"); put(S/"Letters"/"will.txt", "my will"); attach(blue); cli("backup", db, blue.root, "--scan"); blue.unplug()
want = {**{"Documents\\"+k: v for k, v in tree(S).items()}, **{"Pictures\\"+k: v for k, v in tree(P).items()}}
os.rename(W, "C:/Gone"); W.mkdir(); attach(red)
def same(d, what):
    g = tree(d); print(f"  COMPARE {what}: {len(g)} files, missing {[k for k in want if k not in g][:5]}, differ {[k for k in want if k in g and g[k] != want[k]][:5]}, extra {[k for k in g if k not in want][:5]}")
@step
def cli_():
    cli("recover", red.root, W/"cli.brodalf"); cli("restore", W/"cli.brodalf", W/"cliback"); same(W/"cliback", "command line")
G = {}
RB = ("Restore everything as it was backed up last", "Restore everything", "Restore to", "Restore into", "Restore it", "Restore", "Yes", "Not now", "Close", "OK")
@step
def gui():
    a = G["a"] = UI(None, wait=5); a.see("newpc", main=True); 
    a.pick("Recover", quiet=True) or a.menu("File->Recover the database from a backup drive...")
    a.idle(); 
    for i in range(7):
        ds = a.dialogs(); 
        if not ds: break
        a.see(f"recover-{i}"); sv = [(w, c) for w in ds for c in w.descendants(class_name="Edit") if c.control_id() in (1001, 1148)]
        if sv: settext(sv[0][1], str(W/"back.brodalf")); [c.click() for c in sv[0][0].descendants(class_name="Button") if c.control_id() == 1]; time.sleep(2)
        elif not a.pick("Recover", "Open it", "Open", "Search", "Look", "Yes", "Not now", "Close", "OK"): break
        a.idle()
    a.newlog(); a.see("recovered", main=True)
@step
def gui_restore():
    a = G["a"]; (W/"b").mkdir(); a.esc(); clicktab(a, 6); a.button("Restore everything"); flow(a, "all", RB, folder=W/"b"); a.see("all-end"); same(W/"b", "window, Red only")
@step
def blue_comes():
    a = G["a"]; a.esc(); red.unplug(); time.sleep(3); attach(blue); time.sleep(4); a.idle(); a.see("blue", main=True); flow(a, "blue", ("Bring", "Yes", "Close", "OK")); a.see("blue-end")
    a.button("Restore everything"); flow(a, "all2", RB, folder=W/"b"); a.see("all2-end"); same(W/"b", "window, Blue too")
    a.esc(); a.close()
