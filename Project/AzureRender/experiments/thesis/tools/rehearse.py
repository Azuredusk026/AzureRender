"""Capture the public demo client only. Hold pauses on the presentation timeline."""
import ctypes as c
from ctypes import wintypes as w
import os
from pathlib import Path
import subprocess
import sys
import time

from PIL import ImageGrab

user=c.windll.user32
user.SetProcessDPIAware()
# Seconds, UI events, caption. Numeric events are Windows virtual keys.
SCRIPT=[
    (0,[], 'Fox · Run   /   观察耳朵、尾巴和腿部交叠处'),
    (9,[36], '定格在第 0 帧，观察前后腿的分界。'),
    (14,['O'], '相机和姿态保持不变，开启内轮廓。'),
    (19,['K'], '第 8 帧  /  观察前腿的交叠。'),
    (24,['K'], '第 16 帧  /  低多边形的棱线也会触发描边。'),
    (30,['F','O'], 'Flight Helmet  /  只看卡通着色，注意软管接缝。'),
    (35,[(625,510)], '将软管放大四倍。'),
    (40,['O'], '打开内轮廓，比较软管和背后支架的边界。'),
    (46,[36,'V'], '基础色只在当前像素的着色中使用。'),
    (51,['V'], '相邻表面的法线与深度决定内轮廓。'),
    (57,['V'], '三档光照形成卡通明暗。'),
    (61,['V'], '遮罩中的白线来自中心与上下左右四点的差异。'),
    (67,['V','I'], '比较之前固定机位、姿态、光照和图像尺寸。'),
    (74,['I','1'], '传统多遍  /  从已经写出的附件读取。'),
    (81,['2'], '子通道  /  在同一渲染通道读取当前像素。'),
    (88,['3'], '动态局部读取  /  同样保留描边所需的法线与深度。'),
    (95,['D'], '同帧比较  /  右下角标出任何不同的像素。'),
    (102,[(323,299)], '同步放大三幅图。差异像素数和最大通道差均为零。'),
    (110,['R'], '独立进程配对，基线均值减去变体均值。正值表示节省时间。'),
    (118,['G'], 'C 组含完整描边。观察零差线两侧的区组。'),
    (125,['P'], '切换到另一条路径，核对收益是否超过 0.01 毫秒。'),
    (132,['N'], '同一负载也有波动。一个配对点不能代表整台设备。'),
    (139,['T'], 'Pixel 7 历史球体只用于回归，不能与桌面头盔直接配对。'),
    (147,[39], '核对手机归档的运行标识、原始时间和摘要。'),
    (155,['T'], '回到 RTX 4060 Laptop GPU 上的头盔样本。'),
    (161,[39], '按两次独立运行的均值复算时间差。'),
    (171,[37,'G'], '本批桌面描边结果不足以推荐更快的路径。手机头盔仍待实测。')
]


def capture(exe,out):
    out.mkdir(parents=True)
    env=dict(os.environ)
    env.pop('THESIS_PRIVATE_SCENE',None)
    proc=subprocess.Popen([exe],env=env)
    hwnd=None
    try:
        for _ in range(150):
            handle=user.FindWindowW('AzureThesisDemo',None)
            pid=w.DWORD()
            if handle and user.GetWindowThreadProcessId(handle,c.byref(pid)) and pid.value==proc.pid:
                hwnd=handle
                break
            time.sleep(.1)
        if not hwnd:
            raise RuntimeError('demo unavailable')
        time.sleep(1)
        rc=w.RECT()
        user.GetClientRect(hwnd,c.byref(rc))
        wr=w.RECT()
        user.GetWindowRect(hwnd,c.byref(wr))
        user.SetWindowPos(hwnd,0,10,10,1440+wr.right-wr.left-rc.right,900+wr.bottom-wr.top-rc.bottom,0)
        time.sleep(.3)
        user.GetClientRect(hwnd,c.byref(rc))
        if (rc.right,rc.bottom)!=(1440,900):
            raise RuntimeError('unexpected client area')
        start=time.monotonic()
        for i,(t,keys,_) in enumerate(SCRIPT):
            for k in keys:
                if isinstance(k,tuple):
                    user.SendMessageW(hwnd,0x201,1,(k[1]<<16)+k[0])
                else:
                    user.SendMessageW(hwnd,0x100,ord(k) if isinstance(k,str) else k,0)
            time.sleep(.15)
            for j in range(135 if not i else 1):
                if not i:
                    time.sleep(max(0,start+j/15-time.monotonic()))
                picture=ImageGrab.grab(window=hwnd)
                if picture.size!=(1440,900) or not picture.getbbox():
                    raise RuntimeError(f'capture failed {picture.size}')
                picture.save(out/f'{i}-{j}.png',compress_level=1)
    finally:
        if hwnd:
            user.PostMessageW(hwnd,16,0,0)
        else:
            proc.terminate()
        proc.wait(timeout=15)


def encode(root,video):
    import imageio_ffmpeg
    def stamp(t):
        return f'00:{t//60:02}:{t%60:02},000'
    subs=[]
    for i,(t,_,title) in enumerate(SCRIPT):
        end=SCRIPT[i+1][0] if i+1<len(SCRIPT) else 180
        subs.append(f'{i+1}\n{stamp(t)} --> {stamp(end)}\n{title}\n')
    video.with_suffix('.srt').write_text('\n'.join(subs),encoding='utf-8-sig')
    ffmpeg=imageio_ffmpeg.get_ffmpeg_exe()
    args=[ffmpeg,'-v','error','-n','-f','image2pipe','-framerate','15','-vcodec','png',
          '-i','-','-i',str(video.with_suffix('.srt')),'-c:s','mov_text',
          '-metadata:s:s:0','language=zho','-disposition:s:0','default','-c:v','libx264','-threads','4','-preset','veryfast','-crf','16',
          '-pix_fmt','yuv420p','-movflags','+faststart',str(video)]
    with subprocess.Popen(args,stdin=subprocess.PIPE) as p:
        for i,(t,_,title) in enumerate(SCRIPT):
            end=SCRIPT[i+1][0] if i+1<len(SCRIPT) else 180
            frame=(root/f'{i}-0.png').read_bytes()
            for j in range(15*(end-t)):
                p.stdin.write(frame if i else (root/f'0-{j}.png').read_bytes())
        p.stdin.close()
        if p.wait():
            raise RuntimeError('encoding failed')
    if imageio_ffmpeg.count_frames_and_secs(str(video))!=(2700,180.0):
        raise RuntimeError('duration mismatch')


if __name__=='__main__':
    {'capture':capture,'encode':encode}[sys.argv[1]](*map(Path,sys.argv[2:]))
