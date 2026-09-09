import secrets
import base64

value = base64.b32encode(secrets.token_bytes(16)).decode().rstrip("=")
print(value)
