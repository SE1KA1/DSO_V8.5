from pathlib import Path

p = Path(r"D:\DSO_V8.5\Exp\Lab28_USB_CDC\MDK-ARM\gen_uvprojx.py")
t = p.read_text(encoding="utf-8")

old_app = ("APP_SRC = [\n"
           "    ('main.c', r'..\\App\\main.c'),\n"
           "    ('usbh_conf.c', r'..\\App\\usbh_conf.c'),\n"
           "]")
new_app = ("APP_SRC = [\n"
           "    ('main.c', r'..\\App\\main.c'),\n"
           "    ('usbd_conf.c', r'..\\App\\usbd_conf.c'),\n"
           "    ('usbd_desc.c', r'..\\App\\usbd_desc.c'),\n"
           "    ('usbd_cdc_if.c', r'..\\App\\usbd_cdc_if.c'),\n"
           "]")
t = t.replace(old_app, new_app)

t = t.replace("    'stm32h7xx_hal_hcd.c',", "    'stm32h7xx_hal_pcd.c',")

start = t.index("USBH_SRC = [")
end = t.index("]", start) + 1
block = (
    "USBD_SRC = [\n"
    "    ('usbd_core.c', r'..\\..\\..\\Libraries\\STM32_USB_Device_Library\\Core\\Src\\usbd_core.c'),\n"
    "    ('usbd_ctlreq.c', r'..\\..\\..\\Libraries\\STM32_USB_Device_Library\\Core\\Src\\usbd_ctlreq.c'),\n"
    "    ('usbd_ioreq.c', r'..\\..\\..\\Libraries\\STM32_USB_Device_Library\\Core\\Src\\usbd_ioreq.c'),\n"
    "    ('usbd_cdc.c', r'..\\..\\..\\Libraries\\STM32_USB_Device_Library\\Class\\CDC\\Src\\usbd_cdc.c'),\n"
    "]"
)
t = t[:start] + block + t[end:]
t = t.replace("USBH_SRC", "USBD_SRC")
t = t.replace("usbh_files", "usbd_files")
t = t.replace("USB_Host", "USB_Device")

t = t.replace(
    r"r'..\..\..\Libraries\STM32_USB_Host_Library\Core\Inc'",
    r"r'..\..\..\Libraries\STM32_USB_Device_Library\Core\Inc'")
t = t.replace(
    r"r'..\..\..\Libraries\STM32_USB_Host_Library\Class\MSC\Inc'",
    r"r'..\..\..\Libraries\STM32_USB_Device_Library\Class\CDC\Inc'")

p.write_text(t, encoding="utf-8")
print("patched")
