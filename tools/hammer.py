"""Random changes while the pretend band plays, looking for freezes, stops and anything over the limit. Run: python tools/hammer.py [seed]"""
import sys,time,random,tempfile,pathlib; sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent.parent / "tests"))
from test_mixer import App
random.seed(int(sys.argv[1]) if len(sys.argv) > 1 else 3); a=App(pathlib.Path(tempfile.mkdtemp())/'data',8797); a.ok("scan"); a.wait(lambda: not a.state()["plugins"]["on"],60)
P=[a.plugin("Test Kit"),a.plugin("Test Stereo")]; a.ok("sound",on=True); n=0; end=time.time()+100; bad=[]
while time.time()<end:
    s=a.state(); st=[*s["inputs"],*s["fx"],*s["mixes"],s["main"]]; x=random.choice(st); sl=[p for c in st for p in c["plugins"]]; k=random.random(); n+=1
    if k<.35: a.call("/api/set",[{"at":x["id"]+"/fader","to":random.uniform(-40,10)}])
    elif k<.5 and len(x["plugins"])<8: a.do("addPlugin",id=x["id"],plugin=random.choice(P))
    elif k<.6 and sl: a.do("turn",id=random.choice(sl)["id"],index=0,to=random.random())
    elif k<.66 and sl: a.do("removePlugin",id=random.choice(sl)["id"])
    elif k<.7 and sl: a.do("movePlugin",id=random.choice(sl)["id"],by=random.choice([-1,1]))
    elif k<.74 and sl: a.do("openPlugin",id=random.choice(sl)["id"])
    elif k<.8 : a.do("undo")
    elif k<.805: a.do("split",id=x["id"],on=random.random()<.7,freq=random.random()<.5)
    elif k<.81: a.do("ab",id=x["id"])
    elif k<.815: a.do("startCheck",steps=random.random()<.5,monitors=True)
    elif k<.82: a.do("record",on=random.random()<.5)
    elif k<.822: a.do("buildMix")
    elif k<.83: a.do("saveScene",name=str(n))
    elif k<.87 and s["scenes"]: a.do("goScene",id=random.choice(s["scenes"])["id"])
    elif k<.89: a.do("remove",id=x["id"])
    elif k<.91: a.do("addChannel",name="N%d"%n)
    elif k<.93: a.do("copyChain",id=x["id"],to=random.choice(st)["id"])
    elif k<.95: a.do("edit",id=x["id"],stereo=random.random()<.5)
    elif k<.97: a.do("card",buffer=random.choice([32,64,128,256])); a.do("sound",on=True)
    elif sl: a.do("retryPlugin",id=random.choice(sl)["id"])
    m=a.meters()
    if not m["running"]: time.sleep(.5); m=a.meters(); m["running"] or bad.append("stopped")
    for i in [y["id"] for y in s["mixes"]]+["main"]:
        if i in m["strips"] and max(m["strips"][i][2:4])>-5.9: bad.append((i,m["strips"][i]))
print(n,"changes, problems:",bad[:5]); time.sleep(3); a.kill(); a.start(); print("reopened with",len(a.state()["inputs"]),"channels", a.state()["note"]); a.kill()
