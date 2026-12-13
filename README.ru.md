![banner](banner.png)

# Sexynos-WOA — Galaxy Note8 (greatlte)

Windows 11 ARM64 на Samsung Galaxy Note8 (SM-N950F, Exynos 8895).
Порт [Sexynos-WOA](https://github.com/Lumid-Off/Sexynos-WOA), автор —
[idklolhello](https://github.com/idklolhello).

[English](README.md) | **Русский**

## Отказ от ответственности

Всё на свой страх и риск. Не отвечаю за сломанные устройства, SD-карты,
потерянные данные и взорванные батареи.

## Что работает

- UEFI + загрузка с UFS, меню
- Экран и тач, S Pen
- Батарея/зарядка
- Mali-G71 (нестабильно)

Не работают: кнопки, Wi-Fi, USB host, звук, Bluetooth.

## Установка (только Note8)

[Install/README.ru.md](Install/README.ru.md) и
[Docs/GREATLTE.ru.md](Docs/GREATLTE.ru.md) (разметка и отличия).

```powershell
.\Install\install-windows.ps1 -Iso D:\win11arm64.iso -Yes
```

## Лицензия

MIT. См. [LICENSE](LICENSE).

---

Проект сделан на 99.9% нейросетью. Сорян.
