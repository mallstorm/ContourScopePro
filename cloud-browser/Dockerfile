FROM debian:bookworm-slim AS browser
RUN apt-get update && apt-get install -y --no-install-recommends \
    ca-certificates chromium fonts-liberation fonts-dejavu-core novnc openbox tini websockify x11vnc xauth xvfb \
    && rm -rf /var/lib/apt/lists/* \
    && useradd --uid 10001 --create-home --shell /usr/sbin/nologin session
COPY --chmod=0555 start-browser.sh /usr/local/bin/start-contour-browser
USER 10001:10001
ENTRYPOINT ["/usr/bin/tini","-g","--","/usr/local/bin/start-contour-browser"]

FROM debian:bookworm-slim AS tor
RUN apt-get update && apt-get install -y --no-install-recommends ca-certificates tor \
    && rm -rf /var/lib/apt/lists/*
COPY torrc /etc/tor/contour.torrc
USER debian-tor
ENTRYPOINT ["/usr/bin/tor","-f","/etc/tor/contour.torrc"]

FROM debian:bookworm-slim AS i2p
RUN apt-get update && apt-get install -y --no-install-recommends ca-certificates i2pd \
    && rm -rf /var/lib/apt/lists/*
COPY i2pd.conf /etc/i2pd/contour.conf
USER i2pd
ENTRYPOINT ["/usr/sbin/i2pd","--conf=/etc/i2pd/contour.conf","--datadir=/var/lib/i2pd","--daemon=false"]
