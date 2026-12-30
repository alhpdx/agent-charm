"""Speech conditioning for the C152's small speaker, mono 24 kHz PCM16."""
import numpy as np
from scipy.ndimage import maximum_filter1d, uniform_filter1d
from scipy.signal import butter, sosfilt

def watch_pcm(pcm):
    x=np.frombuffer(pcm,dtype='<i2')/32768.0
    if not len(x): return pcm
    # Keep low-frequency energy from using up the little speaker's headroom.
    x=sosfilt(butter(2,155,'highpass',fs=24000,output='sos'),x)
    x+=.55*sosfilt(butter(2,[1200,4400],'bandpass',fs=24000,output='sos'),x)
    # Offline look-ahead. Smooth the gain across syllables, then constrain short peaks.
    rms=np.sqrt(np.maximum(0,uniform_filter1d(x*x,2400)))
    gain=uniform_filter1d(np.minimum(9,.27/np.maximum(rms,.001)),960)
    y=x*gain
    peak=maximum_filter1d(np.abs(y),721)
    # The smoothing window is narrower than the peak window so loud samples stay bounded.
    y*=uniform_filter1d(.90/np.maximum(.90,peak),361)
    return np.rint(np.clip(y,-.90,.90)*32767).astype('<i2').tobytes()
