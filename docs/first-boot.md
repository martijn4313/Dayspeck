---
description: "First boot of the Dayspeck ESP8266 weather display: the setup WiFi network, connecting to your network and setting the location."
---

# First boot

1. If there are no WiFi credentials yet the device starts its own network immediately. With a saved
   network it waits 90 s after power-on, and 5 minutes after a restart (such as a firmware update) or when a
   working network drops. While its own network is on it keeps trying the saved network every 30 s (when no
   phone is connected to it) and switches back as soon as that works.
   The OLED shows the network name (**Dayspeck**), its password and `192.168.4.1`.
2. Join that network and stay connected if the phone warns that it has no internet. Open
   `http://192.168.4.1` in a browser (include `http://`; there is no automatic login page). Sign in with user **`admin`** and the password
   from the display. The default password is `moto` plus six hex digits derived from the chip ID.
3. Enter your WiFi network in the *WiFi connection* card and save it. The device tries it for up to 30 seconds;
   the phone may disconnect from Dayspeck during this attempt. If the connection fails, reconnect to Dayspeck
   and correct the settings. If it succeeds, reconnect your phone to your own WiFi and open the device's
   `.local` address, or find its IP address in your router. **Set your own admin password**; the device
   restarts after a password change.
4. Once the device is on your WiFi, open its page again and search for your town or village under
   *Change location*. (The search needs internet; in the setup network you can type the coordinates
   instead.)
5. Afterwards the page is at `http://dayspeck-xxxx.local`: every device has its own name. After the first
   successful WiFi connection on each boot, the display shows its `.local` address, the setup/admin password
   and the configured location for five seconds. Locations without a name, including network-based
   locations, show their coordinates. The name is also under *WiFi connection*, where you can rename it (to
   `kitchen`, say). See the [web UI](web-ui.md) for what each card does.

![Connected boot screen with a named location, long credentials, coordinates and a long location name](images/boot-info.png){ .center }

If the WiFi connection is lost later, the device keeps retrying on its own and only opens the setup
network again after 5 minutes without a connection.

If the page does not load, check that the phone is still connected to Dayspeck, temporarily disable mobile
data and VPN, and check its WiFi details: the router address should be `192.168.4.1` and the phone should
have a `192.168.4.x` address. The serial monitor at 115200 baud reports startup and network transitions
without passwords. Firmware uploads preserve the filesystem; uploading the filesystem replaces its settings.
`Setup AP: 1 connected client(s)` confirms a phone joined; `HTTP: request for /` confirms that its request
reached the web server. The `HTTP: listener after setup AP` line reports whether the HTTP listener started.
