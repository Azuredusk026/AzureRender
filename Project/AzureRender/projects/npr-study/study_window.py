"""Choose the initial editor client area. The project controls render resolution."""
import ctypes
from ctypes import wintypes


def layout(work_width, work_height, dpi):
    if work_width<=0 or work_height<=0 or not 72<=dpi<=768:
        raise ValueError("Invalid display metrics")
    # Keep the title bar, resize borders and taskbar outside the client area.
    available = min((work_width-24*dpi//96)//16,(work_height-48*dpi//96)//9)
    units = next((n for n in (120,100,85,80) if n<=available),max(8,available))
    width,height = 16*units,9*units
    # At short heights let the panel switch to its compact padding. Just making
    # the font smaller can select normal padding again and hide the last rows.
    logical = height*96/dpi
    if logical<580:
        scale = min(100,max(78,round(100*logical/565)))
    elif logical<720:
        scale = max(75,(height-12)*9600//(720*dpi))
    else:
        scale = 100
    return width,height,scale/100


def current():
    user = ctypes.windll.user32
    user.SetProcessDPIAware()
    area = wintypes.RECT()
    if not user.SystemParametersInfoW(48,0,ctypes.byref(area),0):  # SPI_GETWORKAREA
        raise ctypes.WinError()
    return layout(area.right-area.left, area.bottom-area.top, user.GetDpiForSystem())


if __name__=="__main__":
    try:
        width,height,scale = current()
    except (AttributeError,OSError,ValueError):
        width,height,scale = 1600,900,.82
    print(width,height,f"{scale:.2f}")
