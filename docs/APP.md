# How an app talks to Pipit

The iPhone app is still in progress. This page is what it is being built from, and you can use it to write your own.

![The app's screens and how they connect](../images/blueprint/app.png)

An app pairs once over Bluetooth, then reads messages and sends commands, nearby over Bluetooth or far away over the internet. Nobody types a key or a password.

## Bluetooth addresses

Every address is `7b1e00XX-5c3a-4b8e-9d2f-1a6c4e8b2f10`, with these two characters in place of `XX`:

| XX | Name | Use |
|---|---|---|
| `10` | Pairing service | Scan for this. Seen only while pairing is open |
| `01` | Main service | Scan for this later, to find a paired tracker |
| `02` | Command | Write |
| `03` | Status | Read, and turn on notifications |
| `04` | Info | Read, and turn on notifications |
| `05` | Pair | Write, and turn on notifications |
| `06` | Update | Not used yet. Updates over Bluetooth are off |
| `07` | Alert | Turn on notifications |

## Pairing

Holding the button for 3 seconds opens pairing for 2 minutes. The two sides then talk through Pair. The first byte, in hex, says what each message is.

| Step | From | Bytes |
|---|---|---|
| 1 | App | `01 01` |
| 2 | Tracker | `81`, then a 32-byte promise |
| 3 | App | `02`, the app's public key (65), a random number (16) |
| 4 | Tracker | `82`, its public key (65), its random number (16) |
| 5 | Tracker | Beeps the code. The app shows the same four digits |
| 6 | Owner | Presses the tracker's button once |
| 7 | Tracker | `83`, then an encrypted message with its `id` and `fw` |

The app sends `03` to hear the code again, or `04` to stop. The tracker answers `F0` if pairing is closed, or `F1` for a bad key.

**Work out the key and the code.** Keys are P-256, in the 65-byte form Apple's CryptoKit calls x963. A plus sign means joined end to end.

1. SHA-256 of tracker key + tracker number must equal the promise from step 2. If not, stop.
2. Shared secret = the app's private key with the tracker's public key (ECDH).
3. Salt = SHA-256 of the text `pipit-pair-1` + tracker key + tracker number + app key + app number.
4. Secret key = HKDF-SHA256 of the shared secret, with that salt, info `pipit owner key`, 32 bytes.
5. Code = the same HKDF with info `pipit code`. For each of the first four bytes, the digit is 1 plus the byte's lowest two bits.

**Test values, so you can check an app without a tracker:**

| Value | Test example |
|---|---|
| App private key | `01` repeated 32 times |
| Tracker private key | `02` repeated 32 times |
| Tracker number | `33` repeated 16 times |
| App number | `44` repeated 16 times |
| Promise | `9ba1fa481ff85bb6614cd5d26a7fb876ae53f739f9a88d67568b9a0a5236bf2c` |
| Secret key | `888a4eee958508b8347fabc27518fec83aa9331015556cddd86ef49913599a9c` |
| Code | 2 3 2 4 |

## Messages

Every message is AES-256-GCM: a 12-byte nonce, the encrypted text, then a 16-byte tag. CryptoKit calls this the combined form.

| To test | Value |
|---|---|
| Key | `000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f` |
| Message | `000102030405060708090a0b7635e02df0d5f22bbd71b7e9d48c084db60780eb81508fccf41c4963c1ff836558` |
| You should get | `1766500000 beep 5` |

Far away, the tracker and the app meet at a free public relay, `broker.hivemq.com`, with MQTT 3.1.1 on port 1883. There is no server to run, no account and no password. The relay only passes on encrypted messages. Give the app its own client id, such as the tracker's `id` plus `-app-` and a random part: with the tracker's own `id`, the relay would drop the tracker.

`ID` is the tracker's `id`:

| Topic | What it carries | Kept for later? |
|---|---|---|
| `pipit/ID/status` | Position, battery, last event | Yes |
| `pipit/ID/info` | Settings and version | Yes |
| `pipit/ID/alert` | A short copy of each new event | No |
| `pipit/ID/track` | History you asked for | No |
| `pipit/ID/cmd` | Commands from the app | Yes |

### Status

| Field | Meaning |
|---|---|
| `state` | `awake`, `find`, `asleep` or `flying` |
| `lat`, `lon` | Last position. Ignore them while `t` is 0 |
| `t` | When that position was measured, in Unix seconds |
| `fix` | `false` if it has moved since that position |
| `acc` | How exact the position is, in metres |
| `speed`, `sats` | Speed in km/h, and satellites used |
| `batt` | Rough battery percent, or −1 if not known yet |
| `signal` | Cell signal in dBm. Closer to zero is better |
| `event` | `none`, `movement`, `button`, `lowBattery`, `leftZone` or `backInZone` or `test` |
| `eventId` | Goes up by 1 with every event |
| `armed` | `true` if the movement alert is on |
| `cmd`, `ok` | Time number of the last command, and whether all of it worked |
| `v` | Message version, now 3 |

### Info

`id`, `name`, `fw`, `report`, `findrate`, `checkin`, `awake`, `sens`, `light`, `zone`, `zoneLat`, `zoneLon`, `zoneM`, `motion`, `history`, `push`.

`push` is about [Lock Screen alerts](#lock-screen-alerts-far-away): `off`, `ready` (set up, nothing sent yet), `ok` (Apple took the last one) or `failed` (Apple refused the key or the record).

### History

It comes in pieces of up to 10 points. Each piece has `part`, `last`, `cmd` and `points`, and a point is time, latitude, longitude. Subscribe before you ask.

## Commands

1. Write the current time in Unix seconds, a space, then the command, such as `1766500000 beep 5`.
2. Encrypt it with a new random nonce.
3. Write it to Command over Bluetooth, or publish it to `pipit/ID/cmd`, retained, with QoS 1.
4. Wait for a status whose `cmd` is your time number.

Each time number must be higher than the last, which stops anyone replaying an old message. Join several commands with a semicolon. Only the newest message waits for a sleeping tracker.

| Command | What it does | Allowed values |
|---|---|---|
| `beep 9` | Beeps for that many seconds | 1 to 60 |
| `buzz 5` | Vibrates for that many seconds | 1 to 60 |
| `stop` | Stops sound and vibration | |
| `locate` | Finds a new position now. It leaves the cell network for up to 3 minutes | |
| `find 30` | Fast positions for that many minutes | 1 to 240 |
| `normal` | Ends find mode | |
| `arm`, `disarm` | Movement alert on or off | |
| `zone 43.6532 -79.3832 150` | Safe zone: latitude, longitude, metres | 50 to 100000 m |
| `zone off` | Removes the safe zone | |
| `fly 8` | All radios off for that many hours | 1 to 24 |
| `history 24` | Sends saved positions from the last hours | 1 to 720 |
| `name Red Bike` | Changes the name | Up to 16 characters |
| `report 120` | Seconds between positions while moving | 30 to 3600 |
| `findrate 45` | The same in find mode | 30 to 300 |
| `checkin 60` | Minutes between check-ins while asleep | 5 to 1440 |
| `awake 5` | Still minutes before it sleeps | 0 to 1440, 0 = never |
| `sens 8` | Motion sensitivity, 1 is the most sensitive | 1 to 127 |
| `light on`, `light off` | Status light | |
| `status`, `info` | Sends that message now | |
| `push CONTAINER development` | Where Lock Screen alerts go. Bluetooth only | `development` or `production` |
| `pushkey KEY_ID KEY` | The key that signs them. Bluetooth only | 64 hex characters |
| `push test` | Sends a test alert, once push is set up | |
| `push off` | Stops them and erases the key. Bluetooth only | |
| `apn NAME` | Changes the SIM network name | |
| `forget` | Erases everything, like a factory reset | |

## Bluetooth alerts on iPhone

1. In Xcode, add **Background Modes** and tick **Uses Bluetooth LE accessories**.
2. Create the `CBCentralManager` with a restore identifier.
3. After pairing, stay connected and turn on notifications for Alert.
4. Each alert is encrypted like every other message, and has `event`, `eventId` and `t`.
5. Show a notification only for an `eventId` you have not seen. The newest alert is sent again each time you reconnect.
6. When the tracker disconnects, call `connect` again straight away. It does not time out.

If someone swipes the app closed, iOS stops these alerts until they open it again.

## Lock Screen alerts far away

This part is optional and off until your app sets it up. Without it, far-away alerts wait until the app is opened: it then reads the last status, which has the newest event.

With it, the tracker saves a small record in your app's own iCloud database (CloudKit) over the SIM, and Apple sends the push. There is still no server to run, but you need a paid Apple Developer account. It has passed its tests on a computer. No real push has been sent yet.

**1. Make a key** on your Mac:

```
openssl ecparam -name prime256v1 -genkey -noout -out eckey.pem
openssl ec -in eckey.pem -pubout
```

**2. Add the public part to CloudKit.** In Xcode, add **iCloud** with **CloudKit**, and **Push Notifications**. Then open your container in the [CloudKit Dashboard](https://icloud.developer.apple.com/dashboard), find **Server-to-Server Keys**, and paste in the public key that the second command printed. Copy the Key ID you get back.

> [!WARNING]
> `eckey.pem` is a secret. Never put it on GitHub or inside an app that you give to others. Paste it once into a setup screen in your own app, and keep it in the Keychain. If you lose a tracker, delete its key in the dashboard and make a new one.

**3. Make the record type.** In Development, add a record type `PipitAlert` with these two fields. Make `tracker` queryable.

| Field | Type | What it holds |
|---|---|---|
| `tracker` | String | The tracker's `id` |
| `m` | String | The alert, encrypted like every other message, in base64 |

**4. Subscribe in the app.** Ask for permission to show notifications, then save this once:

```swift
let sub = CKQuerySubscription(
    recordType: "PipitAlert",
    predicate: NSPredicate(format: "tracker == %@", trackerID),
    subscriptionID: "pipit-\(trackerID)",
    options: .firesOnRecordCreation)
let info = CKSubscription.NotificationInfo()
info.alertBody = "Pipit has an alert"
info.soundName = "default"
info.desiredKeys = ["m"]
info.shouldSendMutableContent = true
sub.notificationInfo = info
try await CKContainer.default().publicCloudDatabase.save(sub)
```

**5. Set up the tracker** over Bluetooth, after pairing. `KEY` is the private key's 32 bytes in hex. In CryptoKit, that is `P256.Signing.PrivateKey(pemRepresentation:).rawRepresentation`.

```
push iCloud.com.example.pipit development
pushkey KEY_ID KEY
```

**6. Test it.** Lock the iPhone and send `push test`. Info should change to `ok`, and the alert should arrive.

**7. Show what happened.** The push says only "Pipit has an alert", because Apple can't read the rest. To show more, add a **Notification Service Extension**. It opens `m` with the tracker's secret key, from a Keychain group it shares with the app, and changes the text. The same alert can also come over Bluetooth, so check `eventId` and show it once.

**Before TestFlight or the App Store**, choose **Deploy Schema Changes** in the dashboard, make sure the key is there for Production too, and send `push` again with `production`. Apple only lets a new kind of subscription be made in Development, so save it there first.

**Good to know**

- The tracker sends the alert before it looks for GPS or sleeps. If it can't, it tries 3 times in a row, then every 10 minutes and at each check-in.
- Apple decides when a push arrives. It can be late, and several can become one.
- Each alert uses roughly 10 KB of SIM data.
- Records stay in your public database until you delete them. Apple can see the tracker's `id`, but not what the alert says.
