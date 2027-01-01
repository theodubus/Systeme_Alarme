# Un mini PC tel que serveur/README.md le suppose : systemd, sudo, un Caddy qui sert un autre site, et fail2ban
ARG BASE
FROM ${BASE}
RUN apt-get update && DEBIAN_FRONTEND=noninteractive apt-get install -y systemd systemd-sysv sudo caddy fail2ban curl ca-certificates iproute2 \
  && systemctl enable caddy fail2ban \
  && printf '{\n\tlocal_certs\n\tskip_install_trust\n}\nautre.essai {\n\trespond "un autre site"\n}\n' > /etc/caddy/Caddyfile
CMD ["/sbin/init"]
