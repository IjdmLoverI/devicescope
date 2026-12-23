# Describe your packets

A packet description is a small JSON file. DeviceScope comes with three examples in the folder
`formats`; copy the one that looks most like your device and change it. If something is wrong, the
program shows the line, the column and the setting, for example:

```
my-device.json. Line 8, column 38, fields[1].type: Unknown value "int16". Allowed: u8, i8, u16, ...
```

A packet is made of these parts, in this order:

| start bytes | length (optional) | fields | checksum (optional) |
| --- | --- | --- | --- |

```json
{
  "name": "Weather station",
  "byteOrder": "little",
  "start": "AA 55",
  "length": { "type": "u8", "counts": "payload", "max": 64 },
  "fields": [
    { "name": "number", "type": "u16", "role": "sequence" },
    { "name": "temperature", "type": "i16", "scale": 0.01, "unit": "°C", "min": 10, "max": 40 }
  ],
  "checksum": { "type": "crc16-modbus", "byteOrder": "little", "from": "start" }
}
```

## Settings

| Setting | Meaning |
| --- | --- |
| `name` | Shown in the window. A text, or `{ "en": "...", "uk": "..." }`. Required |
| `description` | A note for people, shown as a hint in the Connect window |
| `byteOrder` | `little` or `big`, for the length and the fields. Required |
| `start` | 1 to 8 bytes in hex. Two or more make false starts rare. Required |
| `length.type` | `u8`, `u16` or `u32` |
| `length.counts` | `payload` (the fields, the default) or `packet` (everything, from the first start byte to the checksum) |
| `length.max` | The longest payload that is accepted, up to 4096. Required. A longer packet is shown as "bad length" in the raw log. Keep it close to the real one: a damaged length then does less harm |
| `checksum.type` | `none`, `sum8`, `sum16`, `crc16-modbus`, `crc16-ccitt-false`, `crc16-xmodem`, `crc16-kermit`, `crc32` |
| `checksum.from` | Where the checked part begins: `start` (default), `length` or `payload`. It always ends right before the checksum |
| `checksum.byteOrder` | The same as `byteOrder` when it is left out |

Without `length` all packets have the size of the fields. With it a packet may be longer than the
known fields, up to `max`; the rest is ignored. So you can describe only the first fields, and a
newer device with more of them keeps working.

## Fields

1 to 64 fields, one after another without gaps.

| Setting | Meaning |
| --- | --- |
| `name` | Required, used once |
| `type` | `u8` `i8` `u16` `i16` `u32` `i32` `u64` `i64` `f32` `f64` `bool`. Required |
| `label` | A text, or `{ "en": "...", "uk": "..." }` |
| `scale`, `offset` | Shown value = number × scale + offset |
| `unit` | Like `label`. Fields with the same unit share one scale on the graph |
| `decimals` | Digits after the point on the screen. When left out: three for `f32` and `f64`, otherwise as many as `scale` and `offset` have. Exports are not rounded to these digits; only whole numbers above 2^53 (about 9e15) are rounded, to about 16 digits |
| `min`, `max` | The normal range. Leaving it gives a warning and an event in the recording. The warning ends when the value is clearly inside again, or has been inside for five seconds |
| `role` | `sequence` marks the packet number. It grows by one with every packet and lets the program count lost packets |
