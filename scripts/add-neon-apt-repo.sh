#!/bin/bash
set -euf -o pipefail

apt-add-repository 'deb https://archive.neon.kde.org/user jammy main'
wget -qO - 'https://archive.neon.kde.org/public.key' | apt-key add -
apt update -y
