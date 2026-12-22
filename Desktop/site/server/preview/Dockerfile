# The private preview. tools/preview.sh puts the finished site next to this file.
FROM caddy:2.11-alpine
COPY dist /srv
COPY headers.caddy gate.caddy Caddyfile /etc/caddy/
