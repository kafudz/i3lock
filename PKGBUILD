# Maintainer: kafudz <https://github.com/kafudz>

pkgname=i3lock-kafudz-git
pkgver=2.16
pkgrel=1
pkgdesc="Screen locker for X11 with blurred background and clock (kafudz fork)"
arch=('x86_64' 'aarch64')
url="https://github.com/kafudz/i3lock"
license=('BSD-3-Clause')
depends=('cairo' 'libev' 'libxcb' 'libxkbcommon' 'libxkbcommon-x11' 'pam'
         'xcb-util' 'xcb-util-image' 'xcb-util-xrm')
makedepends=('git' 'meson')
provides=("i3lock=${pkgver%%.r*}")
conflicts=('i3lock')
backup=('etc/pam.d/i3lock')
source=("i3lock::git+https://github.com/kafudz/i3lock.git")
sha256sums=('SKIP')

pkgver() {
  cd i3lock
  printf '2.16.r%s.g%s' "$(git rev-list --count HEAD)" "$(git rev-parse --short=7 HEAD)"
}

build() {
  arch-meson i3lock build
  meson compile -C build
}

check() {
  meson test -C build --print-errorlogs
}

package() {
  meson install -C build --destdir "$pkgdir"
  install -Dm644 i3lock/LICENSE "$pkgdir/usr/share/licenses/$pkgname/LICENSE"
}
