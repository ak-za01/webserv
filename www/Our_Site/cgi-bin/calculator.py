#!/usr/bin/python3

import os
from urllib.parse import parse_qs

params = parse_qs(os.environ.get("QUERY_STRING", ""))

result = "Enter two numbers"

try:
    a = float(params.get("a", ["0"])[0])
    b = float(params.get("b", ["0"])[0])
    op = params.get("op", ["+"])[0]

    if op == "+":
        result = a + b
    elif op == "-":
        result = a - b
    elif op == "*":
        result = a * b
    elif op == "/":
        result = a / b

except (ValueError, ZeroDivisionError):
    result = "Invalid calculation"

print("Content-Type: text/html")
print()

print(f"""
<!DOCTYPE html>
<html>
<head>
    <title>CGI Calculator</title>
</head>
<body>
    <h1>Python CGI Calculator</h1>

    <form method="GET">
        <input type="number" step="any" name="a" required>

        <select name="op">
            <option value="+">+</option>
            <option value="-">-</option>
            <option value="*">*</option>
            <option value="/">/</option>
        </select>

        <input type="number" step="any" name="b" required>

        <button type="submit">Calculate</button>
    </form>

    <h2>Result: {result}</h2>
</body>
</html>
""")