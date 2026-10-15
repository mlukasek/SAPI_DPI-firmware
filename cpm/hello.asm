; Smallest CP/M program, to test the XMODEM transfer to SAPI (tools/xmodem_send.py)
; Build: E:\SAPI_GIT\Tools\pasmo-0.5.3\pasmo.exe cpm\hello.asm cpm\hello.com

        org 0100h
        ld c,9                  ; BDOS 9: print a string ended by '$'
        ld de,text
        call 5
        ret                     ; back to the CCP
text:   db 'Hello from the DPI-1L (XMODEM)',13,10,'$'
