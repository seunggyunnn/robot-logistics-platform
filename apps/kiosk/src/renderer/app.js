'use strict';

const bridge = window.kiosk;
const screenRoot = document.querySelector('#screen');
const actions = document.querySelector('#actions');
const kioskName = document.querySelector('#kiosk-name');
const demoBadge = document.querySelector('#demo-badge');
const deviceToggle = document.querySelector('#device-toggle');
const announcement = document.querySelector('#announcement');
const deviceNames = ['SO-ARM101', '컨베이어', 'Dobot Magician', 'TurtleBot3'];
const progressSteps = ['접수', '물품 준비', '배송', '수령', '복귀'];
const statusDetails = {
  SUBMITTING: ['주문을 요청하고 있어요', '요청 결과를 확인하고 있어요. 잠시 기다려 주세요.', 0],
  QUEUED: ['주문이 접수됐어요', '순서가 되면 물품을 준비해요.', 0],
  PICKING: ['물품을 집고 있어요', '로봇팔이 주문한 물품을 집고 있어요.', 1],
  TRANSFERRING: ['물품을 옮기고 있어요', '컨베이어가 물품을 적재 지점으로 옮기고 있어요.', 1],
  WAIT_DOCK: ['배송 로봇을 기다리고 있어요', '배송 로봇이 정차하면 물품을 실어요.', 1],
  LOADING: ['물품을 싣고 있어요', '배송 로봇에 주문한 물품을 싣고 있어요.', 1],
  DELIVERING: ['물품을 배송하고 있어요', '배송 로봇이 이 키오스크로 이동하고 있어요.', 2],
  WAIT_RECEIPT: ['물품이 도착했어요', '물품을 꺼낸 뒤 수령 확인을 눌러 주세요.', 3],
  RETURNING: ['배송 로봇이 복귀하고 있어요', '수령을 확인했어요. 배송 로봇이 적재 지점으로 돌아가고 있어요.', 4],
  COMPLETED: ['배송을 완료했어요', '배송 로봇이 적재 지점으로 돌아왔어요.', 5],
  ERROR: ['주문 진행 중 문제가 생겼어요', '장비와 주문 상태를 확인할 수 있도록 담당자에게 문의해 주세요.'],
  REJECTED: ['주문을 접수하지 못했어요', '물품 선택 화면으로 돌아가 다시 요청할 수 있어요.'],
  UNKNOWN: ['주문 상태를 확인할 수 없어요', '새로고침으로 주문 상태를 다시 확인해 주세요.'],
};

let snapshot = {
  demo: false,
  connected: false,
  products: [],
  kioskName: '키오스크 A',
  devices: [],
  state: 'IDLE',
  color: null,
  orderId: null,
  message: '',
  pending: false,
};
let selectedColor = null;
let confirming = false;
let monitoring = false;
let request = null;
let previousView = '';
const scrollPositions = new Map();

function escapeText(value) {
  return String(value).replace(/[&<>"']/g, (character) => ({
    '&': '&amp;',
    '<': '&lt;',
    '>': '&gt;',
    '"': '&quot;',
    "'": '&#39;',
  })[character]);
}

function icon(name) {
  return `<span class="icon icon-${name}" aria-hidden="true"></span>`;
}

function button(label, action, { secondary = false, disabled = false } = {}) {
  return `<button class="${secondary ? 'secondary-button' : 'primary-button'}" type="button" data-action="${action}"${disabled ? ' disabled' : ''}>${label}</button>`;
}

function route() {
  return `
    <dl class="route">
      <div><dt>출발지</dt><dd>물류 창고</dd></div>
      ${icon('arrow')}
      <div><dt>도착지</dt><dd>${escapeText(snapshot.kioskName)}</dd></div>
    </dl>`;
}

function parcel() {
  return '<img class="parcel" src="../../assets/parcel.png" alt="" draggable="false">';
}

function connectionNotice() {
  if (snapshot.connected) return '';
  const message = snapshot.message || (bridge ? '서버 연결을 확인해 주세요.' : '키오스크 연결을 사용할 수 없어요.');
  return `
    <div class="notice">
      <p>${escapeText(message)}</p>
      <button class="small-button" type="button" data-action="refresh"${bridge && !snapshot.pending ? '' : ' disabled'}>새로고침</button>
    </div>`;
}

function selectedProduct() {
  return snapshot.products.find((product) => product.color === selectedColor);
}

function selection() {
  const productCount = snapshot.products.length;

  return {
    content: `
      <div class="mode" aria-label="배송 방식">
        <span class="mode-current">여기서 받기</span>
        <button class="mode-unavailable" type="button" disabled>다른 곳으로 보내기</button>
      </div>
      ${route()}
      ${connectionNotice()}
      <section class="products" aria-labelledby="selection-title">
        <div class="product-heading">
          <h1 id="selection-title">물품 선택</h1>
          <span class="product-count">총 ${productCount}개</span>
        </div>
        <div class="product-scroll scroll-panel">
          ${productCount ? `<ul class="product-list">
            ${snapshot.products.map((product, index) => {
              const selected = product.color === selectedColor;
              return `<li>
                <button class="product-card" type="button" data-action="select-${index}" aria-pressed="${selected}">
                  ${parcel()}
                  <span>${escapeText(product.name)}</span>
                  ${selected ? icon('check-circle') : ''}
                </button>
              </li>`;
            }).join('')}
          </ul>` : '<p class="empty">선택할 수 있는 물품이 없어요.</p>'}
        </div>
      </section>`,
    footer: button('선택 확인', 'confirm', { disabled: !snapshot.connected || !selectedProduct() || snapshot.pending }),
  };
}

function confirmation() {
  const product = selectedProduct();

  return {
    content: `
      <div class="page-title">
        <h1>주문 내용을 확인해 주세요</h1>
      </div>
      ${connectionNotice()}
      <div class="page-scroll scroll-panel">
        <div class="summary">
          <div class="summary-product">
            ${parcel()}
            <div>
              <p class="summary-label">선택한 물품</p>
              <p class="summary-name">${escapeText(product.name)}</p>
            </div>
          </div>
          ${route()}
        </div>
      </div>`,
    footer: `
      ${button('뒤로', 'selection', { secondary: true })}
      ${button('주문하기', 'order', { disabled: !snapshot.connected || snapshot.pending })}`,
  };
}

function progress(currentStep) {
  if (currentStep === undefined) return '';

  return `<ol class="progress" aria-label="배송 진행 단계">
    ${progressSteps.map((step, index) => `
      <li class="${index < currentStep ? 'step-done' : index === currentStep ? 'step-current' : 'step-upcoming'}"${index === currentStep ? ' aria-current="step"' : ''}>
        <span class="step-dot" aria-hidden="true"></span>
        <span>${step}</span>
        ${index < currentStep ? '<span class="visually-hidden">완료</span>' : ''}
      </li>`).join('')}
  </ol>`;
}

function orderStatus() {
  const submitting = request === 'order' && snapshot.state === 'IDLE';
  const state = submitting ? 'SUBMITTING' : snapshot.state;
  const canReceive = state === 'WAIT_RECEIPT' && snapshot.orderId && snapshot.connected &&
    !snapshot.pending && !request;
  const receiving = state === 'WAIT_RECEIPT' && (snapshot.pending || request === 'receive');
  const terminal = state === 'COMPLETED' || state === 'REJECTED';
  const offline = !snapshot.connected && !terminal && state !== 'ERROR';
  const [title, description, currentStep] = offline
    ? ['주문 상태를 확인 중이에요', '연결이 복구되면 현재 주문 상태를 확인할 수 있어요.']
    : statusDetails[state] || statusDetails.UNKNOWN;
  const product = snapshot.products.find(({ color }) => color === (snapshot.color || selectedColor));
  const productName = escapeText(product?.name || '주문한 물품');
  const showMessage = offline || ['ERROR', 'REJECTED', 'UNKNOWN', 'WAIT_RECEIPT'].includes(state);
  let footer = '';

  if (terminal) {
    footer = button(state === 'COMPLETED' ? '처음으로' : '물품 다시 선택', 'reset', {
      disabled: snapshot.pending || Boolean(request),
    });
  } else if (state === 'ERROR' || (state === 'UNKNOWN' && !snapshot.orderId && !offline)) {
    footer = button('장비 상태', 'toggle-devices');
  } else if (offline || state === 'UNKNOWN') {
    footer = button('새로고침', 'refresh', { disabled: snapshot.pending || !bridge });
  } else if (state === 'WAIT_RECEIPT') {
    footer = button(receiving ? '수령 확인 중' : '수령 확인', 'receive', { disabled: !canReceive });
  }

  return {
    content: `
      <div class="page-scroll status-scroll scroll-panel">
        <div class="page-title">
          <h1>${title}</h1>
          ${state === 'UNKNOWN' && snapshot.message ? '' : '<p>' + description + '</p>'}
        </div>
        ${showMessage && snapshot.message ? `<p class="notice status-notice">${escapeText(snapshot.message)}</p>` : ''}
        <div class="status-product">
          ${parcel()}
          <div>
            <p class="summary-name">${productName}</p>
            ${snapshot.orderId ? `<p class="order-number">주문 번호 ${escapeText(snapshot.orderId)}</p>` : ''}
          </div>
        </div>
        ${progress(currentStep)}
      </div>`,
    footer,
  };
}

function deviceStatus() {
  const devices = deviceNames.map((name) => snapshot.devices.find((device) => device.name === name) || { name });
  const connections = { '연결됨': 'connected', '연결 끊김': 'disconnected' };
  const statuses = { '대기': 'idle', '작업 중': 'busy', '오류': 'error' };

  return {
    content: `
      <div class="page-title title-with-action">
        <h1>장비 상태</h1>
        <button class="small-button" type="button" data-action="refresh"${snapshot.pending || !bridge ? ' disabled' : ''}>새로고침</button>
      </div>
      ${snapshot.connected ? '' : '<p class="notice monitor-notice">주문 서버에 연결되지 않았어요.</p>'}
      <div class="device-scroll scroll-panel">
        <ul class="device-list">
          ${devices.map((device) => {
            const connection = Object.hasOwn(connections, device.connection)
              ? device.connection : '확인 불가';
            const status = Object.hasOwn(statuses, device.status)
              ? device.status : '확인 불가';

            return `<li class="device-card">
              <div>
                <h2>${escapeText(device.name)}</h2>
                <p class="device-connection ${connections[connection] || 'unknown'}">
                  <span class="connection-dot" aria-hidden="true"></span>${connection}
                </p>
              </div>
              <span class="device-badge ${statuses[status] || 'unknown'}">${status}</span>
            </li>`;
          }).join('')}
        </ul>
      </div>`,
    footer: '',
  };
}

function render() {
  const active = document.activeElement;
  const activeAction = active?.dataset.action;
  const view = monitoring ? 'devices' : snapshot.state !== 'IDLE' || request === 'order' ? 'status' :
    confirming && selectedProduct() ? 'confirmation' : 'selection';
  const scrollPanel = screenRoot.querySelector('.scroll-panel');

  if (scrollPanel) scrollPositions.set(previousView, scrollPanel.scrollTop);
  if (kioskName.textContent !== snapshot.kioskName) kioskName.textContent = snapshot.kioskName;
  demoBadge.hidden = !snapshot.demo;
  deviceToggle.innerHTML = monitoring ? `${icon('back')} 돌아가기` : `${icon('pulse')} 장비 상태`;

  const pages = { devices: deviceStatus, status: orderStatus, confirmation, selection };
  const { content, footer } = pages[view]();
  screenRoot.dataset.view = view;
  screenRoot.innerHTML = content;
  actions.hidden = !footer;
  actions.innerHTML = footer;

  const nextScrollPanel = screenRoot.querySelector('.scroll-panel');
  if (nextScrollPanel) nextScrollPanel.scrollTop = scrollPositions.get(view) || 0;

  if (view !== previousView && previousView) {
    screenRoot.focus({ preventScroll: true });
  } else if (active && !active.isConnected && activeAction) {
    const buttons = document.querySelectorAll('button[data-action]');
    const replacement = [...buttons].find((candidate) => candidate.dataset.action === activeAction && !candidate.disabled);
    (replacement || screenRoot).focus({ preventScroll: true });
  }

  const statusHeading = view === 'status' ? screenRoot.querySelector('h1').textContent : '';
  if (announcement.textContent !== statusHeading) announcement.textContent = statusHeading;
  previousView = view;
}

function update(next) {
  if (request && (next.pending || next.state !== snapshot.state ||
      next.connected !== snapshot.connected || next.orderId !== snapshot.orderId || next.message !== snapshot.message)) {
    request = null;
  }
  snapshot = next;
  if (snapshot.state !== 'IDLE') confirming = false;
  if (snapshot.state === 'IDLE' && !selectedProduct()) {
    selectedColor = null;
    confirming = false;
  }
  render();
}

document.addEventListener('click', (event) => {
  const trigger = event.target.closest('button[data-action]');
  if (!trigger || trigger.disabled) return;
  const { action } = trigger.dataset;

  if (action.startsWith('select-')) {
    const index = Number(action.slice('select-'.length));
    selectedColor = snapshot.products[index]?.color || null;
    render();
    return;
  }

  switch (action) {
    case 'toggle-devices':
      monitoring = !monitoring;
      render();
      break;
    case 'confirm':
      if (!selectedProduct() || !snapshot.connected || snapshot.pending) return;
      confirming = true;
      scrollPositions.delete('confirmation');
      render();
      break;
    case 'selection':
      confirming = false;
      render();
      break;
    case 'order':
      if (!confirming || !selectedProduct() || !snapshot.connected || snapshot.pending || request || snapshot.state !== 'IDLE') return;
      request = 'order';
      render();
      bridge.order(selectedColor);
      break;
    case 'receive':
      if (snapshot.state !== 'WAIT_RECEIPT' || !snapshot.orderId || !snapshot.connected || snapshot.pending || request) return;
      request = 'receive';
      render();
      bridge.receive();
      break;
    case 'refresh':
      if (bridge && !snapshot.pending) bridge.refresh();
      break;
    case 'reset':
      if (!['COMPLETED', 'REJECTED'].includes(snapshot.state) || snapshot.pending || request) return;
      selectedColor = null;
      scrollPositions.clear();
      request = 'reset';
      render();
      bridge.reset();
      break;
  }
});

render();
if (bridge) {
  const unsubscribe = bridge.subscribe(update);
  window.addEventListener('pagehide', () => unsubscribe(), { once: true });
}
