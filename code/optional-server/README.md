# Optional: your own server

**You can skip this whole folder.** Pipit works without it, using a free public test server.

You only need it for two things:

- **Alerts on the Lock Screen while the app is closed.** This also needs a paid Apple developer account.
- **Updating the tracker over Bluetooth**, with `sign.js`.

## Run the server

1. Rent a small Linux server with Docker, and point a web address at it.
2. Copy this folder to it.
3. Run `DOMAIN=your.address docker compose up -d`.
4. Put your address in `DEFAULT_SERVER`, near the top of `Pipit.ino`.
5. For Lock Screen alerts, put your Apple push key in a `keys` folder and fill in the Apple lines in `compose.yaml`.

## Sign an update

1. Run `node sign.js key` once. Paste the line it prints over the `UPDATE_KEY` line in `Pipit.ino`, then load that onto the tracker with a cable.
2. For each update, run `node sign.js Pipit.ino.bin`. It makes `Pipit.pipit`, the file the app sends.

Back up `update.pem` and never share it. Git ignores it here, so it is not uploaded.

## Known limit

The tracker's server password travels unencrypted. Someone who captured it could block or delay messages, but could not read them.
