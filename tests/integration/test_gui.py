import os
import time
from harness import Machine, check

ICON_X = 64


def icon_y(index):
    return 16 + index * 84 + 22


def run():
    m = Machine()
    try:
        if not check("gui: boot", m.boot()):
            return
        m.move_to(ICON_X, icon_y(3))
        m.double_click()
        check("gui: double-clicking the Calculator icon opens it", m.wait_for(r"wm: show Calculator", 10), m.log()[-300:])
        m.move_to(ICON_X, icon_y(2))
        m.double_click()
        check("gui: double-clicking the Text Editor icon opens it", m.wait_for(r"wm: show Text Editor", 10))
        m.type("Hello from the GUI test")
        m.monitor("sendkey ctrl-s", 0.5)
        check("gui: Ctrl+S saves the file and shows a notification",
              m.wait_for(r"notify: Saved /home/user/documents/notes.txt", 10), m.log()[-300:])
        m.move_to(40, 785)
        m.click()
        m.move_to(100, 642)
        m.click()
        check("gui: the Start menu opens the Task Manager", m.wait_for(r"wm: show Task Manager", 10))
        m.move_to(300, 60)
        m.click()
        out = m.output("cat documents/notes.txt")
        check("gui: text saved in the editor can be read in the terminal", "Hello from the GUI test" in out, out)
        out = m.output("ps")
        check("gui: GUI apps are user processes", "calculator" in out and "editor" in out, out)
        m.key("f3", 0.5)
        check("gui: F3 switches to virtual desktop 2", m.wait_for(r"wm: desktop 2", 5))
        m.move_to(ICON_X, icon_y(4))
        m.double_click()
        check("gui: an app opened on desktop 2 stays there", m.wait_for(r"wm: show System Monitor", 10))
        m.move_to(993, 785)
        m.click()
        check("gui: the taskbar button switches back to desktop 1", m.wait_for(r"wm: desktop 1", 5))
        m.move_to(300, 34)
        m.press()
        m.move_to(700, 500)
        m.move_to(1083, 785)
        m.release()
        check("gui: dragging a window onto desktop 4 moves it there",
              m.wait_for(r"wm: moved Terminal to desktop 4", 5), m.log()[-300:])
        path = os.path.join(m.dir, "screen.ppm")
        m.screendump(path)
        time.sleep(0.5)
        ok = os.path.exists(path) and os.path.getsize(path) > 1000000
        check("gui: the desktop renders at full resolution", ok)
    finally:
        m.stop()
