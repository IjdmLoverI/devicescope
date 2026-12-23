"""Opens the exported workbook with openpyxl, a reader we did not write, and checks the cells."""

import sys

import openpyxl

book = openpyxl.load_workbook(sys.argv[1])
assert book.sheetnames == ["Data", "Events", "Session"], book.sheetnames

rows = list(book["Data"].iter_rows(values_only=True))
assert rows[0][:5] == ("Time", "Seconds", "Packet number", "Temperature, °C", "Humidity, %"), rows[0]
assert len(rows) == 12, len(rows)
time, seconds, number, temperature, *_ = rows[6]
assert (seconds, number, temperature) == (0.6, 6, 20.5), rows[6]
assert abs(time.microsecond - 600_000) < 2_000, time

events = list(book["Events"].iter_rows(values_only=True))
assert events[1][1:] == ("limit", 'above, "limit"'), events

session = {row[0]: row[1] for row in book["Session"].iter_rows(values_only=True)}
assert session["Good packets"] == 11 and session["Broken packets"] == 1, session
assert session["Lost packets"] == 1, session
print("The workbook is correct:", session)
