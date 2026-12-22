# Build it from the root of the repository:
#   docker build -f Desktop/site/server/Dockerfile -t open-site .
FROM node:24-alpine AS build
WORKDIR /open
COPY Desktop/site/package.json Desktop/site/package-lock.json Desktop/site/
RUN npm ci --prefix Desktop/site
COPY brand/lift/mark/favicon.ico brand/lift/mark/
COPY Desktop/tools/installers/branding/mac Desktop/tools/installers/branding/mac
COPY Desktop/webui/tsconfig.json Desktop/webui/
COPY Desktop/webui/lift Desktop/webui/lift
COPY Desktop/webui/sidebar/cloths.ts Desktop/webui/sidebar/tokens.css Desktop/webui/sidebar/
COPY Desktop/webui/welcome/face.ts Desktop/webui/welcome/dela-gothic-one-OFL.txt Desktop/webui/welcome/
COPY Desktop/site Desktop/site
RUN node Desktop/site/build.mjs

FROM caddy:2.11-alpine
COPY --from=build /open/Desktop/site/dist /srv
COPY --from=build /open/Desktop/site/headers.caddy /etc/caddy/
COPY Desktop/site/server/Caddyfile /etc/caddy/
