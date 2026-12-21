# WebServerClient – web based GUI (`tpcWebGUI`)

`tpcWebGUI` has the functionality of `tpcGUI`, displayed in a web browser.
It reads the same configuration files and command line options.

```bash
<build>/bin/tpcWebGUI <build>/config/config_GUI__OFFLINE_190mbar_3332Vdrift_25MHz_NGRAW.json \
   --input.dataFile <comma separated GRAW or ROOT files>
# then open the URL printed at start-up in a browser; stop the server with Ctrl+C (or kill -TERM)
```

It can be run from any directory, see the general run instructions in the
[main README](../README.md#run-instructions). The input options and examples
(test data, MC generator, several JSON files) are the same as for `tpcGUI`,
see the [GUI README](../GUI/README.md).

The server accepts remote connections. At start-up it prints the URL to open, with an access token:

```
tpcWebGUI: open http://hepzc62:8080/?token=8d799db55a8afff2b638bd2a7ab63d38 in a web browser.
```

* Open that URL from any computer that can reach the machine. The browser keeps the token in a
  cookie, and the token is removed from the address bar after the page loads.
* Requests without the token (pages, API, WebSocket) get HTTP 401.
* A new random token is generated at each start; set `--web.accessToken <token>` to keep a fixed one.
* `--web.accessTokenValidUntil 2026-12-14T18:00` (local time) limits the token: after that time
  every request gets HTTP 401 and the browser cookie expires. With a fixed token this gives a link
  valid for a given period that survives server restarts (e.g. a token from `openssl rand -hex 16`).
* Traffic is plain HTTP: on an untrusted network the token can be sniffed. There, run with
  `--web.bindAddress 127.0.0.1` (no token) and use an ssh tunnel instead:
  `ssh -L 8080:localhost:8080 user@analysis-machine`, then open http://localhost:8080/.
* The port must be open in the machine's firewall.

## Options (group `web`)

| option | default | meaning |
|---|---|---|
| `web.port` | 8080 | TCP port |
| `web.bindAddress` | 0.0.0.0 | listening address; `0.0.0.0`: all interfaces (remote access); `127.0.0.1`: this machine only, no token |
| `web.accessToken` | (empty) | token required from browsers; empty: random token generated when remote access is on |
| `web.accessTokenValidUntil` | (empty) | expiry of the token, local time `YYYY-MM-DDTHH:MM`; empty: no expiry |
| `web.documentRoot` | (empty) | directory with the client files; empty: `<install prefix>/web` |
| `web.dataSetDirs` | (empty) | directories (comma separated) with the data-set JSON files (event lists, runs) of the Open dialog |
| `web.grawDataDirs` | (empty) | data directories (comma separated) scanned for the other GRAW runs of the Open dialog; empty: `input.eventListDataPath`, or the directory above the input files |
| `web.urlPrefix` | (empty) | URL path of the GUI, e.g. `/tpcgui` behind a reverse proxy; the URL to open is then `http://host:port/tpcgui/` |

All other options (`input.*`, `display.*`, `online.*`, `output.*`, ...) are the same as for `tpcGUI`.

## Architecture

```
browser (web/index.html, app.js, Plotly.js)
   │  HTTP + JSON:  GET /api/view, POST /api/command, GET /api/datasets
   │  WebSocket /ws: "update" pushed when the displayed event changes
   ▼
WebGUIServer      Crow web framework (header-only, Boost.Asio), routes and static files
   │  one mutex serialises all calls
   ▼
WebGUIController  tpcGUI logic without widgets (MainFrame + HistoManager equivalent):
                  event source, FileOutput, event log, run conditions, ONLINE rate,
                  conversion of the event histograms and tracks to JSON plot panels
   │
ManualRecoTool    state machine of the clicked track reconstruction (port of MarkersManager)
```

* Server side: [Crow](https://crowcpp.org) v1.3.4, fetched by CMake (`FetchContent`) at configure time,
  used with the Boost.Asio already required by TPCReco. JSON uses Crow's own JSON support.
* Client side: plain HTML/CSS/JavaScript with [Plotly.js](https://plotly.com/javascript/).
  `plotly.min.js` is copied from the python `plotly` package of the container (or downloaded),
  so the GUI works without internet access.
* ONLINE mode: `DirectoryWatch` (Utilities) calls the server through a C++ callback;
  connected browsers are notified over the WebSocket.

## Functionality (as in tpcGUI)

* Next ("▶ & Save": writes the event, see Output file) / Previous (◀) / Reset event. For GRAW input, ▶ on the last event of a chunk opens the
  next chunk of the run (all AsAd files), ◀ on the first event the previous one; the chunk files are
  found on disk (their timestamps differ, e.g. `..44.531_0000.graw` is followed by `..44.540_0001.graw`).
  Other controls: go to event id, go to frame, open a data set (below), Exit (top right: closes
  the output file and stops the server for all browsers).
* Data sets (click the "Data set" box in the top bar): no single files, but
  * data-set JSON files in `web.dataSetDirs`, each with a name, a description and the settings
    of its data (`input.geometryFile`, `conditions`, `pedestal`, `hitFilter`, `beamParameters`);
    relative paths are relative to the JSON file. Opening one applies its settings on top of the
    start-up configuration (the event source is created again). Two kinds:
    * event lists: `input.eventList`, `input.eventListDataPath`; the first listed event is shown,
      e.g. `{"name": "...", "input": {"eventList": "...", "eventListDataPath": "...",
      "geometryFile": "..."}, "conditions": {"pressure": "110", ...}, "beamParameters": {"energy": "8.26"}}`;
    * runs: `input.dataFile` (files of the first chunk); ▶ / ◀ continue through the chunks. The
      HIgS 2022 and 2026 runs are made from the logbooks by `Analysis/python/makeRunList.py
      --campaign 2022|2026` (`resources/HIgS_2022_runs/`, `HIgS_2026_runs/`, grouped by
      campaign; logbook metadata in `run`). Runs without a geometry file for their working point
      cannot be opened;
  * other GRAW runs found in `web.grawDataDirs` (and their subdirectories, one level) without a
    data set, grouped by directory; a run is all files (AsAd streams, chunks) with timestamps
    within 2 s. They are opened with the current settings.
  Runs recorded as one file for all AsAd boards and runs with one file per AsAd board are both
  read (the reader is switched when needed).
* Event list (`input.eventList`, lines "runId , entry , eventId" as for tpcReco; GRAW files
  of each run are searched in `input.eventListDataPath`, default: the parent directory of the
  `input.dataFile` directory; `input.dataFile` may be empty, then the files of the first listed event
  are opened, and `input.eventListDataPath` is required): ▶ / ◀ step through the listed events, and the List box in the top
  bar shows the position; type a number there and press Enter to go to that listed event.
* Z log scale, auto zoom, manual reconstruction mode, event rate display (ONLINE).
* Deconvolution check box: disabled (shows the state only); the deconvolution is switched at
  start-up with `--reconstruction.deconvolutionEnable true` (and `reconstruction.deconvolutionResponseFile`).
* Display modes from the configuration:
  - default (OFFLINE): rec hits with the fitted track (U/V/W), charge profile with the dE/dx
    model, track projection on the readout plane, reconstruction printout in a terminal style cell;
  - raw: U/V/W and time projections of the raw data; always ONLINE, OFFLINE with `display.rawMode`;
  - `display.develMode`: as the default, but instead of the readout plane and the printout the
    width of the hits along each segment (RMS across the track per U/V/W projection, as the
    three-prong fit sees it: dashed the growth threshold, × where the growth is found, ▼ bins with
    two peaks across the track, vertical line the segment end). The panels of this mode are for
    development and can change between versions;
  - `display.technicalMode`: AGET channels.
* Points of another reconstruction (e.g. a neural network): `display.mlPointsFile`,
  a text file with one event per line, `runId eventId` then `x y z` [mm] of the vertex and of each
  track end (`#` lines: comments). The points of the event shown are drawn on the U, V, W projections
  as magenta diamonds (open: vertex, filled: track ends) with dotted lines, next to the track shown
  (default OFFLINE, `display.develMode`, and OFFLINE manual reco).
  A data set can name its own file (`"display": {"mlPointsFile": "..."}`, relative to the JSON file);
  a data set without it shows no such points.
* A data set can also give its own `reconstruction` settings, e.g. the ML model of its pressure and beam
  energy (`"reconstruction": {"tfModelPath": "...", "outputDim": [1, 10], "mlSeed": true}`; `tfModelPath`
  relative to the JSON file). The automatic reconstruction of that data set then uses them, so one server
  serves data sets of different pressures; a data set without them uses the start-up settings.
* Switching manual reco on opens a short help on clicking (with "Do not show again in this
  session": kept for the browser tab session).
* Manual reconstruction starts from the shown track (the automatic reconstruction, or the track
  saved in the output file): it stays displayed, and its points are put in as if they were clicked
  (2-prong: the vertex and the segment ends, 3-prong: the middle and the end of each track, not the
  vertex, so that the vertex found from the track lines is not pinned to the old one). Drag them,
  add segments, and "Fit segments" to update the track; once a point is moved or added, the line of
  the old track is removed from the projections until the next fit. "Clear track" starts from scratch. The same
  when an event is loaded in manual mode and when the 2-/3-prong mode is changed.
  Clicking: "Add segment", then click a point on one U/V/W projection and the same point
  on a second projection (the time is taken from the first click, the third coordinate is calculated
  from the geometry); the first point is the common vertex. "Fit segments" fits and shows the track
  (projections, charge along the track, projection on the readout plane), "Clear track" removes the clicked points/segments and hides the fitted track. The event is written with the clicked track on "Next event".
  Switching manual reco off saves nothing: the clicked track is dropped and the automatic
  reconstruction ("Fit segments" replaces it in the track builder) is made again and shown.
  Before leaving an event with a fitted but unsaved clicked track (Previous, go to event/frame,
  open file, Exit, switching manual reco off), or with clicked points that were not fitted
  (also on Next and Reset), the GUI asks for confirmation. tpcGUI asks the same questions.
* Manual reconstruction modes ("Segment creation" block; changing the mode clears the clicked points):
  * Markers: clicked points are coloured squares (movable); the end points and the vertex of a
    fitted (or automatically reconstructed) track are black dots. While the fitted track is shown
    (after a fit, points not changed since) the clicked lines are white, semi-transparent; they
    get their colours back when a point is moved or added.
  * 2-prong (as above): the first point is the common vertex, then one point per segment end.
    "Fit segments" fits alpha and carbon back-to-back, as the automatic reconstruction: one
    straight line (common direction) and the vertex on it, starting from the line through the two
    clicked ends with the clicked vertex projected on it; the two lengths are then set from the
    charge along the line. When the fit does not improve on that start, the start is shown
    (`TrackBuilder::fitClickedTrackToHits(backToBack)`; `isTwoProngBackToBack` in
    `WebGUIController` switches back to independent directions).
  * 3-prong: "Add track", then click two points on the track (each point on two projections, as
    above); the vertex is not clicked. In every U/V/W projection each track defines a line
    through its two points, and the vertex is where these lines cross: one 3D vertex (time, X, Y)
    is fitted to the lines of all tracks in all three projections (least squares), so its
    projections are consistent. The vertex is drawn as a white square with a black frame and shown
    with the RMS distance of the lines from it. Each segment goes from the vertex to the clicked point of its track
    farther from the vertex (click the second point at the track end). "Fit segments" needs at
    least two tracks. Classes: `ManualRecoTool` (point clicking), `TwoProngRecoTool`,
    `ThreeProngRecoTool`.
  * Correcting clicked points: drag a clicked point (square) on a U/V/W projection. Its time
    changes in all projections and its strip coordinate in the dragged one; the strip coordinate of
    the other projection set by the user is kept and the third one is calculated, as for a click
    (the 3-prong vertex follows). The points stay after "Fit segments": move them and fit again.
    A drag that does not start on a point zooms, as before.
  * Particle types of the fitted clicked track (written to the output file): segments sorted by
    length, 2-prong: alpha (longer) + carbon-12 (one segment: alpha; more than two: unknown),
    3-prong: all alphas. "Total E" in the printout is the sum of the segment energies from
    their ranges.
* Event type bits, written to `<input file>.log` on Next/Previous and to the output file on Next.
* Run conditions: drift velocity, sampling rate, trigger delay.
* Output file (`TPCReco_<first input file>.root`, the same `FileOutput` as tpcGUI): "▶ & Save"
  writes the current event as shown, with the checked event type bits: in manual reco mode the
  fitted clicked track (or the saved / automatic track when nothing was fitted), otherwise the
  automatic reconstruction. Previous, go to event/frame, open and Exit do not save. Saving an event
  again replaces the earlier save: the entries are appended while the GUI runs, and when the GUI is
  closed (Exit or SIGTERM) the file is rewritten with only the last save of each event (run id,
  event id). ONLINE mode (no navigation): every loaded event is written with the automatic
  reconstruction. An event already in the output file (e.g. when going back) is read from it:
  its event type bits are checked again, and in manual reco mode its saved track is shown as the
  saved clicked track (the printout starts with "Read from the output file."). Outside manual
  reco mode the automatic reconstruction is shown.

Differences from tpcGUI:

* All connected browsers share one GUI state (one event source on the server).
* The server is started from the command line; it is stopped with Exit or with Ctrl+C / SIGTERM
  (each closes the output file).
* The ONLINE rate graph gets one point per loaded event (tpcGUI added one per redraw);
  "Reset rate" is usable in ONLINE mode.
* Plots are interactive (zoom, pan, hover values, PNG export from the Plotly toolbar).
* Layout: mode, file name, number of events, event id. and frame are in the top bar. Click the data
  set / file name to open another data set; type an event id. or a frame there and press Enter to go to it
  (Escape restores the current one). The side blocks (Event type, Segment creation, Run conditions)
  are collapsed; the +/− button expands
  them and the browser remembers the choice. Segment creation is open only while manual reco is on.

## JSON command API

`POST /api/command` with one of:

```
{"cmd":"next", "eventType": <bits>}       {"cmd":"previous", "eventType": <bits>}
{"cmd":"reset"}                            {"cmd":"resetRate"}
{"cmd":"gotoEvent", "eventId": n}          {"cmd":"gotoEntry", "entry": n}
{"cmd":"gotoListPosition", "position": n}
{"cmd":"open", "path": "file1,file2,..."}  {"cmd":"openRun", "files": "file1,file2,..."}
{"cmd":"openDataSet", "path": "dataset.json"}
{"cmd":"set", "option": "logScale|autoZoom|recoMode|rate|deconvolution", "value": true|false}
{"cmd":"runConditions", "driftVelocity": v, "samplingRate": r, "triggerDelay": d}
{"cmd":"recoMode", "mode": "2prong|3prong"}
{"cmd":"recoAddSegment"}   {"cmd":"recoClick", "dir": 0|1|2, "x": t, "y": s}
{"cmd":"recoMovePoint", "index": i, "dir": 0|1|2, "x": t, "y": s}
{"cmd":"recoFit"}          {"cmd":"recoClearTrack"}          {"cmd":"exit"}
```

The reply is `{"ok": bool, "error": "...", "view": {...}}`, where `view` is the same document as
`GET /api/view`: `status` (file, event, flags, enabled controls) and `panels` (heatmaps/plots with overlays).
`GET /api/datasets`: data sets for the Open dialog (`eventLists`, `runSets`, `runs`).
