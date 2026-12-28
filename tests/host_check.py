"""Plays the built Linux plugin in a real host (pip install pedalboard mido)."""
import numpy as np, mido
from pedalboard import load_plugin
p=load_plugin("/tmp/bin/VocalRoll.vst3")
sr=48000
m=[mido.Message("note_on",note=69,velocity=100,time=0.5),mido.Message("note_off",note=69,time=1.0)]
a=p.process(m,duration=2.5,sample_rate=sr,num_channels=2,buffer_size=512,reset=False)
print("latency",getattr(p,"_reported_latency_samples",getattr(p,"reported_latency_samples",None)))
x=np.abs(a[0]); on=np.where(x>0.002)[0]
print("shape",a.shape,"first sound at",round(on[0]/sr,3),"last",round(on[-1]/sr,3))
def prof(a): return [round(float(np.abs(a[0][i:i+sr//10]).max()),3) for i in range(0,a.shape[1],sr//10)]
print("1st",prof(a))
s=p.process([],duration=1.5,sample_rate=sr,num_channels=2,buffer_size=512,reset=False); print("silence",prof(s))
b=p.process(m,duration=2.5,sample_rate=sr,num_channels=2,buffer_size=512,reset=False); print("2nd",prof(b))
c=p.process(m,duration=2.5,sample_rate=sr,num_channels=2,buffer_size=512,reset=True); print("reset",prof(c))
