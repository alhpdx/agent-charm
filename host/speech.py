"""Local text to speech with Kokoro, falling back to the macOS voice. Returns 24 kHz mono PCM16."""
import subprocess,tempfile,wave
from functools import cache
from pathlib import Path
import numpy as np

@cache
def kokoro():
    from mlx_audio.tts import load
    return load('mlx-community/Kokoro-82M-bf16')

def _mac(text):
    with tempfile.TemporaryDirectory() as folder:
        path=Path(folder)/'speech.wav'
        subprocess.run(['/usr/bin/say','-o',str(path),'--file-format=WAVE','--data-format=LEI16@24000'],
                       input=text.replace('[[',' ').encode(),check=True,timeout=30)
        with wave.open(str(path)) as w:return w.readframes(w.getnframes())

def say(text,voice='am_michael'):
    from loudness import watch_pcm
    try:
        x=np.concatenate([np.asarray(p.audio,dtype=np.float32).flatten() for p in kokoro().generate(text=text,voice=voice,speed=1.0)])
        if not x.size or not np.isfinite(x).all() or not x.any():raise ValueError('Invalid speech')
        pcm,engine=(np.clip(x,-1,1)*32767).astype('<i2').tobytes(),'kokoro'
    except Exception as e:
        print('Kokoro unavailable, using the macOS voice:',type(e).__name__,flush=True)
        pcm,engine=_mac(text),'macos'
    # The charm accepts at most 20 seconds of audio.
    return watch_pcm(pcm[:960000]),engine
