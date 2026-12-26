FTP2P - dual-pane FTP client for MS-DOS

FTP2P is a fullscreen, two-panel FTP client for DOS. It shows local
files and remote FTP directories side by side, with file transfers
and basic file operations in both directions.

You need an IBM PC compatible running MS-DOS, a network adapter with
an mTCP-compatible packet driver, and a working mTCP configuration.

Example:
  SET MTCPCFG=C:\MTCP.CFG
  FTP2P.EXE ftp.server.com

Load the packet driver first. If you use DHCP, configure networking
with the mTCP DHCP client before starting FTP2P. Connect to an FTP
server from the program interface.

Features:
- upload and download, with interrupted download resume
- passive FTP mode and selectable overwrite policy
- directory navigation, rename, delete and create directory
- internal file viewer and file-type highlighting
- UTF-8 remote filename handling with DOS-compatible local names
- save and restore filenames using DESCRIPT.ION

Limitations:
- no DOS long filename (LFN) support
- no recursive directory copy
- up to 3000 directory entries per panel (memory permitting)
- supported DOS code pages: 437, 850, 858, 852 and 866

DOS filenames are still limited to 8.3. Shift+F5 saves remote names
in DESCRIPT.ION on download and restores them on upload. Use
-descript to swap F5 and Shift+F5.
This does not provide actual LFN support.

FTP is not encrypted. Usernames, passwords and file contents are sent
in clear text. Use it only on networks you trust.

FTP2P is a hobby project and intends to remain an FTP client rather
than a general-purpose file manager.

For details and source code, see:
https://github.com/radozd/ftp2p
