# Sourced by build.sh/dev only for the optional QtDBus demo and its test.
qt_modules+=(Qt6DBus)
mkdir -p target/generated
"$(pkg-config --variable=libexecdir Qt6Core)/moc" src/jank_qt/dbus_receiver.hpp -o target/generated/jqt_dbus_moc.hpp
extra_includes=(-I target/generated)
