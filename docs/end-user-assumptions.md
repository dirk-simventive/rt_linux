# End-user assumptions for the first milking robot

These are preliminary product decisions for the [platform architecture](platform-architecture.md).
Confirm them with prospective dairy farmers and installers before a pilot.

## Working assumptions

| Topic | Decision for the prototype | What to verify on site |
| --- | --- | --- |
| Smartphone | Assume the farmer owns a compatible smartphone. Use the app as the only graphical interface. Omit a fixed touchscreen. | Check every shift has access, including with wet hands, gloves or a lost phone. |
| Connectivity | The farmer supplies barn Ethernet with DHCP or barn Wi-Fi. No manufacturer SIM or cellular subscription. | Test at the robot position. Verify a phone can reach the robot locally, including on wired installations. |
| Setup | Use a router-style phone wizard and temporary protected robot Wi-Fi. | Try installation and recovery after a changed Wi-Fi password without a technician. |
| Internet outage | Continue autonomous operation for at least two hours. Keep local app access when the farm network works. | Disconnect the uplink, test cow decisions and logging, then check reconciliation. Test loss of the farm router separately. |
| Power | Assume a farm backup generator. Defer an optional UPS. | Confirm generator coverage, transfer delay, safe shutdown behaviour and recovery after interrupted power. |
| Alarms | Send one-way notifications for a robot stop, urgent attention and lost connectivity. No acknowledgement required. | Test with the phone locked and in overnight settings. Check the operator can hear local warnings. |
| Animal welfare | The robot takes locally permitted protective actions independently of the farmer's response. | Review intervention and release procedures with operators and the machine safety team. |

A cloud heartbeat timeout indicates lost contact. It cannot identify whether
the cause is the connection, robot or power supply. A disconnected phone may
receive no timely notification. Retain independent local warnings, emergency
stop and the physical controls needed for safe intervention.

## Evidence behind the smartphone assumption

The surveys measure different populations. None establishes that every
operator at a prospective dairy installation has a suitable phone.

| Market | Evidence | Limitation |
| --- | --- | --- |
| Türkiye | [KKB 2023 survey, p. 50](https://www.kkb.com.tr/Resources/ContentFile/Tarimsal-gorunum-saha-arastirma-raporu2023.pdf#page=50) reported 86% smartphone ownership among surveyed farmers. | Covers farmers across sectors. |
| Brazil | [ABMRA 2021 survey](https://abmra.org.br/produtores-rurais-aguardam-com-expectativa-volta-dos-eventos-presenciais-mostra-8a-pesquisa-abmra-habitos-do-produtor-rural/) reported 94% ownership among 3,048 producers. | Includes crop and livestock producers. |
| Chile | [SUBTEL 2025 survey, p. 41](https://www.subtel.gob.cl/wp-content/uploads/2026/02/Informe-Final-Acceso-y-Uso-Internet-2025_03.pdf#page=41) reported 94.6% smartphone use among rural respondents. | Rural use is only a proxy for farmer ownership. |
| Argentina | [INTA 2022 research](https://www.argentina.gob.ar/noticias/en-el-campo-el-uso-de-la-tecnologia-alcanza-al-90-de-las-actividades) describes agricultural app and platform use. | Farmer smartphone ownership remains unverified. |

Farmhouse connectivity alone does not establish barn coverage. For example,
[a Brazilian farm survey reported by MilkPoint](https://www.milkpoint.com.br/noticias-e-mercado/giro-noticias/produtores-veem-propriedades-com-buracos-de-conectividade-240067/)
found 59.6% of surveyed producers had coverage only at farm headquarters.

## Questions that could change the design

1. Who operates each shift and who receives night alarms? Which phones,
   languages and accessibility features must the app support?
2. Which tasks need a person at the machine? Walk through cleaning, training
   a new cow, attachment failure, release and recovery with a flat phone.
3. How are cows identified? Which herd system owns treatment restrictions,
   eligibility and recent milking history? How are changes handled offline?
4. How many robots share a herd? Who coordinates decisions if the farm
   network fails?
5. Which daily figures and exports matter? Who may view records, approve
   remote service and authorize diagnostic recordings?
6. When can an empty robot be taken out of service for an update? Who
   approves the window and verifies that operation can resume?
