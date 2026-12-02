# mtr-gui: the Windows GUI

`mtr-gui.exe` is a Windows program with a window. It does the same work
as `mtr agent` and `mtr run`. It uses the same code and the same agent
protocol, so `mtr-gui` operates with `mtr` and with the Python version.

`mtr-gui` runs on Windows 98, Windows XP and later, and on Windows 7 x64
and later. It is one file. It needs only the DLLs of Windows. The CI
builds it with the toolchain and the MFC of clang-retro (refer to
[building.md](building.md)).

The window has two pages:

| Page | Use it on | It does the work of |
|---|---|---|
| Run (D-Modem side) | The machine that operates D-Modem | `mtr run` |
| Agent (modem side) | The machine of the physical modem | `mtr agent` |

`mtr-gui` keeps the values of the fields in the registry
(`HKEY_CURRENT_USER\Software\D-Modem\mtr-gui`). The values come back
when you start the program again.

## How to operate the physical modem (the Agent page)

1. Start `mtr-gui.exe` on the machine of the physical modem.
2. Click the **Agent (modem side)** tab.
3. In **Modem port**, select or type the serial port of the modem (for
   example `COM3`).
4. In **Speed**, select the speed of the port. For a USB modem, the speed
   has no effect.
5. In **Listen on**, type the address for the clients. `0.0.0.0:7356`
   accepts clients from other machines. `127.0.0.1:7356` accepts clients
   from this machine only.
6. In **Token**, type a shared password.
7. Click **Start**.

The log shows each client. If **Show the AT transcript** is set, the log
also shows each AT command and each result. Click **Stop** to stop the
agent. The agent stops after the current request. A dial can take
90 seconds.

> **WARNING: THE AGENT LETS EACH CLIENT WITH THE TOKEN OPERATE THE
> MODEM.** Use `0.0.0.0` only on a trusted LAN. Always set a token. If
> the token is empty, each machine that can connect can operate the
> modem.

## How to run the test (the Run page)

1. Start the agent on the machine of the physical modem. Use the Agent
   page or `mtr agent`.
2. Start `mtr-gui.exe` on the machine of D-Modem.
3. Click the **Run (D-Modem side)** tab.
4. Type the values of the fields:

   | Field | Value |
   |---|---|
   | D-Modem port | The port of D-Modem: a COM port, or `tcp://host:port` for a serial server |
   | Agent | The address of the agent (`host:port`). Select this to use an agent. |
   | Token | The token of the agent |
   | Local port | The port of a physical modem on this machine. Select this if you do not use an agent. |
   | Profile | The profile of the physical modem (for example `conexant-hcf`) |
   | Modem dials | The number that the physical modem dials to get to D-Modem |
   | D-Modem dials | The number or the SIP URI that D-Modem dials to get to the physical modem |
   | Bytes | The test data in each direction. The default is 20000 bytes. |
   | Repeat | The number of times to run each case |
   | Output | The output folder. If it is empty, the folder is `mtr-<date>-<time>` in the current folder. |

5. In **Cases**, set the check box of each case to run. Click **All** or
   **None** to set or clear all the check boxes.
6. Click **Probe** to read the identification of the two modems. The
   answers go into `probe.json` in the output folder.
7. Click **Start** to run the selected cases.

The results list shows a line for each run. The log shows the progress
and the errors. Click **Stop** to stop the run after the current case.
At the end, read `summary.md` and `results.json` in the output folder.
[usage.md](usage.md) tells what the cases do and what the files contain.

You cannot close the window while a run or the agent operates. Stop it
first.

## Limits

- The Run page uses the built-in profiles and the built-in matrix. To use
  other files, use `mtr run --profiles FILE --matrix FILE`.
- The Run page does not show the AT transcript. The transcript of each
  case is in the output folder.
- On Windows 98, some functions of MFC that the program does not use are
  only stubs. This has no effect on `mtr-gui`.
