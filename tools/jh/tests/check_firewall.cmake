# check_cli runs with only the fixture directory on PATH. Keep separate
# runtime and saved rules so a successful check requires both protocols.
function(check_firewall)
  set(state "${JH_WORK}/firewall-state")
  file(MAKE_DIRECTORY "${state}")
  set(ENV{JH_TEST_RULES} "${state}")
  set(driver "${firewall_bin}/fixture")
  file(WRITE "${driver}" [=[#!/bin/sh
set -eu
tool=${0##*/}
cd "$JH_TEST_RULES"
case "$tool $*" in
    'ip -4 route show default') echo 'default via 192.168.22.1 dev fixture0';;
    'ip -4 route show scope link') echo '192.168.22.0/24 dev fixture0';;
    'ss -H -ltn '*) echo 'LISTEN 0 0 0.0.0.0:8266';;
    'ss '*) exit 0;;
    'nft list ruleset') echo 'table inet filter { }';;
    'iptables -t filter -n -L INPUT') exit 0;;
    'iptables -t filter -S INPUT') [ -f permissive ] && echo '-P INPUT ACCEPT';;
    'iptables -t filter '*)
        case "$*" in *'-p tcp '*) p=tcp;; *'-p udp '*) p=udp;; *) exit 91;; esac
        case "$3" in
            -C) test -f "$p";;
            -I) shift 5; echo "-A INPUT $*" > "$p";;
            *) exit 92;;
        esac;;
    'apt-get update') exit 0;;
    'apt-get install -y iptables-persistent')
        test "$DEBIAN_FRONTEND" = noninteractive
        ln -s "$0" "${0%/*}/netfilter-persistent";;
    'systemctl enable netfilter-persistent.service') : > enabled;;
    'systemctl is-enabled netfilter-persistent.service') test -f enabled;;
    'iptables-save -f /etc/iptables/rules.v4')
        for p in tcp udp; do read -r line < "$p"; echo "$line"; done > saved;;
    'cat /etc/iptables/rules.v4') while read -r line; do echo "$line"; done < saved;;
    'ufw status') echo 'Status: active';;
    'ufw show added') while read -r line; do echo "$line"; done < added;;
    'ufw allow '*) echo "$*" >> added;;
    'firewall-cmd --state') echo running;;
    'firewall-cmd --get-zone-of-interface fixture0') echo public;;
    'firewall-cmd '*)
        store=runtime
        if [ "$1" = --permanent ]; then store=permanent; shift; fi
        test "$1 $2" = '--zone public'
        case "$4" in *'protocol="tcp"'*) p=tcp;; *'protocol="udp"'*) p=udp;; *) exit 93;; esac
        case "$3" in
            --query-rich-rule) test -f "$store-$p";;
            --add-rich-rule) test ! -f "$store-$p"; echo "$4" > "$store-$p";;
            *) exit 94;;
        esac;;
    *) exit 95;;
esac
]=])
  file(CHMOD "${driver}" PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE)
  foreach(program IN ITEMS ip iptables systemctl iptables-save apt-get ss cat nft ufw firewall-cmd
      netfilter-persistent)
    file(REMOVE "${firewall_bin}/${program}")
  endforeach()
  foreach(program IN ITEMS ip systemctl iptables-save apt-get ss cat nft)
    file(CREATE_LINK "${driver}" "${firewall_bin}/${program}" SYMBOLIC)
  endforeach()
  invoke(1 ${firewall_args} --yes)
  contains("${stderr}" "unmanaged native nftables" "unmanaged firewall refusal")
  file(REMOVE "${firewall_bin}/nft")
  file(CREATE_LINK "${driver}" "${firewall_bin}/iptables" SYMBOLIC)
  invoke(1 ${firewall_args} --yes)
  contains("${stderr}" "port is already in use" "occupied TCP listener")
  file(REMOVE "${firewall_bin}/ss")
  file(WRITE "${state}/permissive" "")
  invoke(0 ota firewall --check --json)
  contains("${stdout}" "iptables-permissive" "default private route")
  contains("${stdout}" "192.168.22.0/24" "automatic LAN selection")
  file(REMOVE "${state}/permissive")
  invoke(0 ${firewall_args} --dry-run)
  if(EXISTS "${firewall_bin}/netfilter-persistent" OR EXISTS "${state}/tcp")
    message(FATAL_ERROR "Inspection installed a persistence package or firewall rule")
  endif()
  invoke(0 ${firewall_args} --yes)
  invoke(0 ${firewall_args} --check)
  file(READ "${state}/saved" saved)
  foreach(protocol IN ITEMS tcp udp)
    contains("${saved}" "-A INPUT -i fixture0 -s 192.168.22.0/24 -p ${protocol} --dport 8266"
      "scoped and saved ${protocol} rule")
  endforeach()
  string(REPLACE "-p udp" "-p tcp" wrong "${saved}")
  file(WRITE "${state}/saved" "${wrong}")
  invoke(1 ${firewall_args} --check)
  file(WRITE "${state}/saved" "${saved}")
  file(REMOVE "${state}/enabled")
  invoke(1 ${firewall_args} --check)
  invoke(0 ${firewall_args} --yes)
  file(CREATE_LINK "${driver}" "${firewall_bin}/ufw" SYMBOLIC)
  foreach(initial IN ITEMS "" "allow in on fixture0 proto tcp from 192.168.22.0/24 to any port 8266\n")
    file(WRITE "${state}/added" "${initial}")
    invoke(1 ${firewall_args} --check)
    invoke(0 ${firewall_args} --yes)
    invoke(0 ${firewall_args} --check)
    file(READ "${state}/added" added)
    foreach(protocol IN ITEMS tcp udp)
      contains("${added}" "allow in on fixture0 proto ${protocol} from 192.168.22.0/24 to any port 8266"
        "persistent ufw rule")
    endforeach()
  endforeach()
  file(REMOVE "${firewall_bin}/ufw")
  file(CREATE_LINK "${driver}" "${firewall_bin}/firewall-cmd" SYMBOLIC)
  invoke(0 ${firewall_args} --yes)
  file(REMOVE "${state}/runtime-tcp" "${state}/runtime-udp")
  invoke(1 ${firewall_args} --check)
  invoke(0 ${firewall_args} --yes)
  foreach(protocol IN ITEMS tcp udp)
    foreach(store IN ITEMS runtime permanent)
      file(READ "${state}/${store}-${protocol}" rule)
      contains("${rule}" "source address=\"192.168.22.0/24\" port port=\"8266\" protocol=\"${protocol}\" accept"
        "${store} firewalld rule")
    endforeach()
  endforeach()
  unset(ENV{JH_TEST_RULES})
endfunction()
check_firewall()
