from t import *
u=ctypes.windll.user32
u.SendMessageTimeoutW.argtypes=[ctypes.c_void_p,ctypes.c_uint,ctypes.c_size_t,ctypes.c_ssize_t,ctypes.c_uint,ctypes.c_uint,ctypes.c_void_p]
class G:
    def __init__(s,db=None,wait=2):
        t=time.time();s.a=App(db,wait);s.w=s.a.win;s.h=s.w.handle;s.act="open";s.stop=False;s.lat={}
        threading.Thread(target=s.ping,daemon=True).start()
    def ping(s):
        r=ctypes.c_size_t()
        while not s.stop:
            t=time.time();ok=u.SendMessageTimeoutW(s.h,0,0,0,0,30000,ctypes.byref(r));d=time.time()-t
            if d>s.lat.get(s.act,0):s.lat[s.act]=d
            if d>.4:print(f"   >> window did not answer for {d:.2f}s during '{s.act}' ok={ok}",flush=True)
            time.sleep(.03)
    def cmd(s,i,name,settle=.5):
        s.act=name;t=time.time();u.PostMessageW(ctypes.c_void_p(s.h),0x111,i,0);time.sleep(.05);s.idle();d=time.time()-t;time.sleep(settle)
        print(f"ACT {name}: window answered again after {d:.2f}s");return d
    def click(s,i,name,settle=.5):
        c=s.ctl(i);s.act=name;t=time.time();u.PostMessageW(ctypes.c_void_p(s.h),0x111,i,c.handle if c else 0);time.sleep(.05);s.idle();print(f"CLICK {name}: {time.time()-t:.2f}s");time.sleep(settle)
    def idle(s):
        r=ctypes.c_size_t();u.SendMessageTimeoutW(s.h,0,0,0,0,60000,ctypes.byref(r))
    def ctl(s,i):
        for c in s.w.descendants():
            if c.control_id()==i:return c
    def txt(s,i):
        b=ctypes.create_unicode_buffer(4000);c=s.ctl(i)
        if not c:return None
        r=ctypes.c_size_t();u.SendMessageTimeoutW(c.handle,0xD,4000,ctypes.cast(b,ctypes.c_void_p).value,0,5000,ctypes.byref(r));return b.value
    def busy(s):
        c=s.ctl(118);return bool(c and c.is_visible() and c.is_enabled())
    def job(s,name,to=600,shots=()):
        "follows a job to its end, prints progress samples"
        s.act=name;t=time.time();last="";n=0;shots=list(shots);quiet=0
        while time.time()-t<to:
            x=(s.txt(117) or "")+" || "+(s.txt(124) or "")
            el=time.time()-t
            if x!=last and el>=n: print(f"   [{el:6.1f}s] {x[:330]!r}");last=x;n=el+2
            if shots and el>shots[0]:s.a.shot(f"{name}-{shots.pop(0)}s")
            if s.busy():quiet=0
            else:
                quiet+=1
                if quiet>6:break
            if s.a.dialogs():
                print("   dialog came");break
            time.sleep(.25)
        print(f"JOB {name} ended after {time.time()-t:.1f}s; ws {s.mem()}; log tail: {(s.txt(102) or '')[-900:]!r}")
    def mem(s): a,b=mem(s.a.p._handle);return f"peakWS {a:.0f}MB commit {b:.0f}MB"
    def dlg(s,ans=None,shot=None):
        r=[]
        for w in s.a.dialogs():
            print("DIALOG",repr(w.window_text()),w.class_name())
            if shot:s.a.shot(shot)
            for c in w.descendants():
                if c.is_visible() and c.window_text():print("     ",c.control_id(),c.class_name(),"on" if c.is_enabled() else "grey",repr(c.window_text()[:400]))
            if w.class_name()=="#32770" :
                try:
                    for e in s.a.uia(w).descendants():
                        if e.element_info.control_type in("Text","Edit") and e.window_text():print("      uia:",repr(e.window_text()[:700]))
                except Exception as x:print("uia",x)
            if ans:
                try:s.a.button(ans,w);print("     pressed",ans)
                except Exception as x:print("   ",x);
            r.append(w)
        return r
    def esc(s):
        for w in s.a.dialogs():
            w.post_message(0x10)
        time.sleep(.5)
    def end(s):
        s.act="close";t=time.time();s.a.close();s.stop=True;print("closed in",time.time()-t);print("WORST ANSWERS",{k:round(v,2) for k,v in sorted(s.lat.items(),key=lambda x:-x[1])[:14]})
