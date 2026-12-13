# Sexynos-WOA — Galaxy Note8 (greatlte)

Windows 11 ARM64 на Samsung Galaxy Note8 (SM-N950F, Exynos 8895).
Порт [Sexynos-WOA](https://github.com/Lumid-Off/Sexynos-WOA), автор —
[idklolhello](https://github.com/idklolhello).

[English](README.md) | **Русский**

## Отказ от ответственности

Всё на свой страх и риск. Я не несу ответственности за сломанные устройства,
сломанные SD-карты, потерянные данные и — как мем — взорванные батареи.
Если что-то загорелось, это ваши проблемы.

## Что работает

- UEFI + загрузка с UFS, меню
- Экран и тач, S Pen
- Кнопки, батарея/зарядка
- Wi-Fi (BCM4361)
- Mali-G71 (нестабильно)

USB host, звук, Bluetooth: не работают.

## Установка

См. [Docs/INSTALL.ru.md](Docs/INSTALL.ru.md) и [Install/README.md](Install/README.md).

```powershell
.\Install\install-windows.ps1 -Iso D:\win11arm64.iso -Yes
```

## Лицензия

MIT. См. [LICENSE](LICENSE).
